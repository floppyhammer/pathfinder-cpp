#include "renderer.h"

#include "../../common/io.h"
#include "../../common/math/mat4.h"
#include "../../common/math/vec3.h"
#include "../../common/timestamp.h"
#include "../../gpu/command_encoder.h"
#include "../../gpu/device.h"
#include "../../gpu/window.h"
#include "../paint/palette.h"

/* clang-format off */
#include "../../shaders/generated/fill_frag_shdbin.h"
#include "../../shaders/generated/fill_vert_shdbin.h"
#include "../../shaders/generated/tile_clip_combine_frag_shdbin.h"
#include "../../shaders/generated/tile_clip_combine_vert_shdbin.h"
#include "../../shaders/generated/tile_clip_copy_frag_shdbin.h"
#include "../../shaders/generated/tile_clip_copy_vert_shdbin.h"
#include "../../shaders/generated/tile_frag_shdbin.h"
#include "../../shaders/generated/tile_vert_shdbin.h"
/* clang-format on */

#include <array>

namespace Pathfinder {

static uint16_t QUAD_VERTEX_POSITIONS[12] = {0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1};

constexpr size_t FILL_INSTANCE_SIZE = 12;
constexpr size_t CLIP_TILE_INSTANCE_SIZE = 16;

// 65536
constexpr size_t MAX_FILLS_PER_BATCH = 0x10000;

constexpr uint32_t DEFAULT_TILE_BATCH_COUNT = 10;

RendererD3D9::RendererD3D9(const std::shared_ptr<Device> &_device, const std::shared_ptr<Queue> &_queue)
    : Renderer(_device, _queue) {
    mask_render_pass_clear =
        device->create_render_pass(TextureFormat::Rgba16Float, AttachmentLoadOp::Clear, "mask render pass clear");

    mask_render_pass_load =
        device->create_render_pass(TextureFormat::Rgba16Float, AttachmentLoadOp::Load, "mask render pass load");

    dest_render_pass_clear =
        device->create_render_pass(TextureFormat::Rgba8Unorm, AttachmentLoadOp::Clear, "dest render pass clear");

    dest_render_pass_load =
        device->create_render_pass(TextureFormat::Rgba8Unorm, AttachmentLoadOp::Load, "dest render pass load");

    auto quad_vertex_data_size = sizeof(QUAD_VERTEX_POSITIONS);

    // Quad vertex buffer. Shared by fills and tiles drawing.
    quad_vertex_buffer_id = allocator->allocate_buffer(quad_vertex_data_size, BufferType::Vertex, "quad vertex buffer");

    auto encoder = device->create_command_encoder("upload quad vertex data");
    encoder->write_buffer(allocator->get_buffer(quad_vertex_buffer_id),
                          0,
                          quad_vertex_data_size,
                          QUAD_VERTEX_POSITIONS);

    queue->submit(encoder, nullptr);
}

void RendererD3D9::set_dest_texture(const std::shared_ptr<Texture> &texture) {
    assert(texture != nullptr);
    dest_texture = texture;
}

std::shared_ptr<Texture> RendererD3D9::get_dest_texture() {
    return dest_texture;
}

void RendererD3D9::update_tile_batch_storage(uint32_t new_tile_batch_count) {
    if (new_tile_batch_count <= tile_batch_storage_count) {
        return;
    }

    uint64_t old_tile_ub_id = tile_ub_id;

    // Create a new uniform buffer.
    tile_ub_id =
        allocator->allocate_buffer(new_tile_batch_count * device->get_aligned_uniform_size(sizeof(TileUniformD3d9)),
                                   BufferType::Uniform,
                                   "tile uniform buffer");

    for (uint32_t i = tile_batch_storage_count; i < new_tile_batch_count; i++) {
        // Set descriptor set.
        auto tile_descriptor_set = device->create_descriptor_set(tile_descriptor_set_layout_);
        // We will update binding 2 (uniform) in draw_tiles() anyway,
        // but let's initialize it with the current buffer here.
        tile_descriptor_set->add_or_update({
            Descriptor::uniform(2, allocator->get_buffer(tile_ub_id)),
            // Unused binding.
            Descriptor::sampled(5, allocator->get_texture(dummy_texture_id), get_default_sampler()),
            // Unused binding.
            Descriptor::sampled(6, allocator->get_texture(dummy_texture_id), get_default_sampler()),
        });
        tile_descriptor_sets.push_back(tile_descriptor_set);
    }

    if (tile_batch_storage_count > 0) {
        allocator->free_buffer(old_tile_ub_id);
    }

    tile_batch_storage_count = new_tile_batch_count;
}

void RendererD3D9::set_up_pipelines() {
    // Fill pipeline.
    {
        // Set vertex attributes.
        std::vector<VertexInputAttributeDescription> attribute_descriptions;
        {
            attribute_descriptions.reserve(3);

            // Quad vertex.
            attribute_descriptions.push_back({0, 2, DataType::u16, 2 * sizeof(uint16_t), 0, VertexInputRate::Vertex});

            // Vertex stride for the second vertex buffer.
            uint32_t stride = sizeof(Fill);

            // Attributes in the second buffer.
            attribute_descriptions.push_back({1, 4, DataType::u16, stride, 0, VertexInputRate::Instance});
            attribute_descriptions.push_back(
                {1, 1, DataType::u32, stride, offsetof(Fill, link), VertexInputRate::Instance});
        }

        fill_ub_id = allocator->allocate_buffer(sizeof(FillUniformD3d9), BufferType::Uniform, "fill uniform buffer");

        {
            std::vector<DescriptorLayout> layouts = {
                DescriptorLayout{0, ShaderStage::Vertex, DescriptorType::UniformBuffer},
                DescriptorLayout{1, ShaderStage::Fragment, DescriptorType::Sampler},
            };

            fill_descriptor_set_layout_ = device->create_descriptor_set_layout(layouts);
        }

        fill_descriptor_set = device->create_descriptor_set(fill_descriptor_set_layout_);
        fill_descriptor_set->add_or_update({
            Descriptor::uniform(0, allocator->get_buffer(fill_ub_id)),
            Descriptor::sampled(1, allocator->get_texture(area_lut_texture_id), get_default_sampler()),
        });

        auto fill_vert_shader = Shader::create_from_shdbin(fill_vert_shdbin, sizeof(fill_vert_shdbin));
        auto fill_frag_shader = Shader::create_from_shdbin(fill_frag_shdbin, sizeof(fill_frag_shdbin));

        auto fill_vert_shader_module = device->create_shader_module(fill_vert_shader, "fill vert");
        auto fill_frag_shader_module = device->create_shader_module(fill_frag_shader, "fill frag");

        fill_pipeline = device->create_render_pipeline(fill_vert_shader_module,
                                                       fill_frag_shader_module,
                                                       attribute_descriptions,
                                                       BlendState::from_equal(),
                                                       fill_descriptor_set_layout_,
                                                       mask_texture_format(),
                                                       "fill pipeline");
    }

    // Tile pipeline.
    {
        // Set vertex attributes.
        std::vector<VertexInputAttributeDescription> attribute_descriptions;
        {
            // Quad vertex.
            attribute_descriptions.push_back({0, 2, DataType::u16, 2 * sizeof(uint16_t), 0, VertexInputRate::Vertex});

            // Vertex stride for the second vertex buffer.
            uint32_t stride = sizeof(TileObjectPrimitive);

            // Attributes in the second buffer.
            attribute_descriptions.push_back({1, 2, DataType::i16, stride, 0, VertexInputRate::Instance});
            attribute_descriptions.push_back(
                {1, 1, DataType::u32, stride, offsetof(TileObjectPrimitive, alpha_tile_id), VertexInputRate::Instance});
            attribute_descriptions.push_back(
                {1, 1, DataType::i32, stride, offsetof(TileObjectPrimitive, path_id), VertexInputRate::Instance});
            attribute_descriptions.push_back(
                {1, 2, DataType::i8, stride, offsetof(TileObjectPrimitive, ctrl), VertexInputRate::Instance});
            attribute_descriptions.push_back(
                {1, 1, DataType::u16, stride, offsetof(TileObjectPrimitive, metadata_id), VertexInputRate::Instance});
        }

        {
            std::vector<DescriptorLayout> layouts = {
                DescriptorLayout{0, ShaderStage::Vertex, DescriptorType::Sampler},
                DescriptorLayout{1, ShaderStage::Vertex, DescriptorType::Sampler},
                DescriptorLayout{2, ShaderStage::VertexAndFragment, DescriptorType::UniformBuffer},
                DescriptorLayout{3, ShaderStage::Fragment, DescriptorType::Sampler},
                DescriptorLayout{4, ShaderStage::Fragment, DescriptorType::Sampler},
                DescriptorLayout{5, ShaderStage::Fragment, DescriptorType::Sampler},
                DescriptorLayout{6, ShaderStage::Fragment, DescriptorType::Sampler},
            };

            tile_descriptor_set_layout_ = device->create_descriptor_set_layout(layouts);
        }

        update_tile_batch_storage(DEFAULT_TILE_BATCH_COUNT);

        auto tile_vert_shader = Shader::create_from_shdbin(tile_vert_shdbin, sizeof(tile_vert_shdbin));
        auto tile_frag_shader = Shader::create_from_shdbin(tile_frag_shdbin, sizeof(tile_frag_shdbin));

        auto tile_vert_shader_module = device->create_shader_module(tile_vert_shader, "tile vert");
        auto tile_frag_shader_module = device->create_shader_module(tile_frag_shader, "tile frag");

        tile_pipeline = device->create_render_pipeline(tile_vert_shader_module,
                                                       tile_frag_shader_module,
                                                       attribute_descriptions,
                                                       BlendState::from_over(),
                                                       tile_descriptor_set_layout_,
                                                       TextureFormat::Rgba8Unorm,
                                                       "tile pipeline");
    }

    create_tile_clip_copy_pipeline();

    create_tile_clip_combine_pipeline();
}

TextureFormat RendererD3D9::mask_texture_format() const {
    return TextureFormat::Rgba16Float;
}

// todo: should handle descriptor set caching during multiple draws per frame (because bound mask texture changes)
void RendererD3D9::reallocate_alpha_tile_pages_if_necessary() {
    // Make sure at least one page is allocated even when there's no alpha tile.
    // Because we use `*mask_storage.framebuffer_id` in several places.
    uint32_t tiles_per_page = MASK_TILES_ACROSS * MASK_TILES_DOWN;
    uint32_t alpha_tile_pages_needed = std::max((alpha_tile_count + tiles_per_page - 1) / tiles_per_page, 1u);

    if (alpha_tile_pages_needed <= mask_storage.allocated_page_count) {
        return;
    }

    auto old_mask_texture_id = mask_storage.texture_id;
    if (old_mask_texture_id) {
        allocator->free_texture(*old_mask_texture_id);
    }

    auto new_size = Vec2I(MASK_FRAMEBUFFER_WIDTH, MASK_FRAMEBUFFER_HEIGHT * alpha_tile_pages_needed);
    auto format = mask_texture_format();

    auto mask_texture_id = allocator->allocate_texture(new_size, format, "mask texture");

    mask_storage = MaskStorage{
        std::make_shared<uint64_t>(mask_texture_id),
        alpha_tile_pages_needed,
    };
}

void RendererD3D9::create_tile_clip_copy_pipeline() {
    // Set vertex attributes.
    std::vector<VertexInputAttributeDescription> attribute_descriptions;
    {
        attribute_descriptions.reserve(2);

        attribute_descriptions.push_back({0, 2, DataType::u16, 2 * sizeof(uint16_t), 0, VertexInputRate::Vertex});

        // Set stride based on Clip.
        attribute_descriptions.push_back({1, 1, DataType::i32, sizeof(Clip) / 2, 0, VertexInputRate::Instance});
    }

    {
        std::vector<DescriptorLayout> layouts = {
            DescriptorLayout{0, ShaderStage::Vertex, DescriptorType::UniformBuffer},
            DescriptorLayout{1, ShaderStage::Fragment, DescriptorType::Sampler},
        };

        tile_clip_copy_descriptor_set_layout_ = device->create_descriptor_set_layout(layouts);
    }

    // Create descriptor set.
    tile_clip_copy_descriptor_set = device->create_descriptor_set(tile_clip_copy_descriptor_set_layout_);
    tile_clip_copy_descriptor_set->add_or_update({
        Descriptor::uniform(0, allocator->get_buffer(fill_ub_id)),
    });

    auto vert_shader = Shader::create_from_shdbin(tile_clip_copy_vert_shdbin, sizeof(tile_clip_copy_vert_shdbin));
    auto frag_shader = Shader::create_from_shdbin(tile_clip_copy_frag_shdbin, sizeof(tile_clip_copy_frag_shdbin));

    auto vert_shader_module = device->create_shader_module(vert_shader, "tile clip copy vert");
    auto frag_shader_module = device->create_shader_module(frag_shader, "tile clip copy frag");

    // We have to disable blend for tile clip copy.
    tile_clip_copy_pipeline = device->create_render_pipeline(vert_shader_module,
                                                             frag_shader_module,
                                                             attribute_descriptions,
                                                             {false},
                                                             tile_clip_copy_descriptor_set_layout_,
                                                             mask_texture_format(),
                                                             "tile clip copy pipeline");
}

void RendererD3D9::create_tile_clip_combine_pipeline() {
    // Set vertex attributes.
    std::vector<VertexInputAttributeDescription> attribute_descriptions;
    {
        attribute_descriptions.reserve(5);

        attribute_descriptions.push_back({0, 2, DataType::u16, 2 * sizeof(uint16_t), 0, VertexInputRate::Vertex});

        uint32_t stride = sizeof(Clip);
        attribute_descriptions.push_back({1, 1, DataType::i32, stride, 0, VertexInputRate::Instance});
        attribute_descriptions.push_back(
            {1, 1, DataType::i32, stride, offsetof(Clip, dest_backdrop), VertexInputRate::Instance});
        attribute_descriptions.push_back(
            {1, 1, DataType::i32, stride, offsetof(Clip, src_tile_id), VertexInputRate::Instance});
        attribute_descriptions.push_back(
            {1, 1, DataType::i32, stride, offsetof(Clip, src_backdrop), VertexInputRate::Instance});
    }

    {
        std::vector<DescriptorLayout> layouts = {
            DescriptorLayout{0, ShaderStage::Vertex, DescriptorType::UniformBuffer},
            DescriptorLayout{1, ShaderStage::Fragment, DescriptorType::Sampler},
        };

        tile_clip_combine_descriptor_set_layout_ = device->create_descriptor_set_layout(layouts);
    }

    // Create descriptor set.
    tile_clip_combine_descriptor_set = device->create_descriptor_set(tile_clip_combine_descriptor_set_layout_);
    tile_clip_combine_descriptor_set->add_or_update({
        Descriptor::uniform(0, allocator->get_buffer(fill_ub_id)),
    });

    auto vert_shader = Shader::create_from_shdbin(tile_clip_combine_vert_shdbin, sizeof(tile_clip_combine_vert_shdbin));
    auto frag_shader = Shader::create_from_shdbin(tile_clip_combine_frag_shdbin, sizeof(tile_clip_combine_frag_shdbin));

    auto vert_shader_module = device->create_shader_module(vert_shader, "tile clip combine vert");
    auto frag_shader_module = device->create_shader_module(frag_shader, "tile clip combine frag");

    // We have to disable blend for tile clip combine.
    tile_clip_combine_pipeline = device->create_render_pipeline(vert_shader_module,
                                                                frag_shader_module,
                                                                attribute_descriptions,
                                                                {false},
                                                                tile_clip_combine_descriptor_set_layout_,
                                                                mask_texture_format(),
                                                                "tile clip combine pipeline");
}

void RendererD3D9::draw(const std::shared_ptr<SceneBuilder> &_scene_builder, bool _clear_dst_texture) {
    auto *scene_builder = static_cast<SceneBuilderD3D9 *>(_scene_builder.get());

    // We are supposed to draw fills before the builder finishes building.
    // However, it seems not providing much performance boost.
    // So, we just leave it as it is for the sake of simplicity.

    clear_dest_texture = _clear_dst_texture;

    alpha_tile_count = 0;

    for (auto &fill : scene_builder->pending_fills) {
        alpha_tile_count = std::max(alpha_tile_count, fill.link + 1);
    }

    // Begin the frame before any allocation or free, so that objects freed during this frame
    // (e.g. the old mask texture) are not recycled immediately while previous frames may still use them.
    uint32_t current_frame_index = device->get_current_frame_index();
    if (current_frame_index != last_frame_index) {
        allocator->begin_frame();
        tile_batch_idx = 0;
        last_frame_index = current_frame_index;
    }

    reallocate_alpha_tile_pages_if_necessary();

    auto encoder = device->create_command_encoder("upload & draw fills, tiles");

    bool has_fills = false;
    uint64_t fill_vertex_buffer_id = 0;

    // No fills to draw.
    if (!scene_builder->pending_fills.empty()) {
        // Upload fills to buffer.
        has_fills = true;
        fill_vertex_buffer_id = upload_fills(scene_builder->pending_fills, encoder);

        // We can do fill drawing as soon as the fill vertex buffer is ready.
        draw_fills(fill_vertex_buffer_id, scene_builder->pending_fills.size(), encoder);
    }

    upload_and_draw_tiles(scene_builder->tile_batches, encoder);

    queue->submit(encoder, nullptr);

    // Clean up.
    if (has_fills) {
        allocator->free_buffer(fill_vertex_buffer_id);
    }

    for (auto tile_vertex_buffer_id : tile_vertex_buffer_ids) {
        allocator->free_buffer(tile_vertex_buffer_id);
    }
    tile_vertex_buffer_ids.clear();

    for (auto z_buffer_texture_id : z_buffer_texture_ids) {
        allocator->free_texture(z_buffer_texture_id);
    }
    z_buffer_texture_ids.clear();

    for (auto clip_buffer_info : clip_buffer_infos) {
        allocator->free_buffer(clip_buffer_info.clip_buffer_id);
    }
    clip_buffer_infos.clear();

    if (temp_mask_texture_id) {
        allocator->free_texture(*temp_mask_texture_id);
        temp_mask_texture_id = nullptr;
    }
}

uint64_t RendererD3D9::upload_fills(const std::vector<Fill> &fills,
                                    const std::shared_ptr<CommandEncoder> &encoder) const {
    auto byte_size = sizeof(Fill) * fills.size();

    auto fill_vertex_buffer_id = allocator->allocate_buffer(byte_size, BufferType::Vertex, "fill vertex buffer");

    allocator->get_buffer(fill_vertex_buffer_id)->upload_via_mapping(byte_size, 0, fills.data());

    return fill_vertex_buffer_id;
}

uint64_t RendererD3D9::upload_z_buffer(const DenseTileMap<uint32_t> &z_buffer_map,
                                       const std::shared_ptr<CommandEncoder> &encoder) const {
    // Prepare the Z buffer texture.
    // Its size is always the same as the dst framebuffer size.
    // Its size should depend on the batch's dst framebuffer, but it's easier to cache it this way.
    auto z_buffer_texture_id =
        allocator->allocate_texture(z_buffer_map.rect.size(), TextureFormat::Rgba8Unorm, "z buffer texture");

    auto z_buffer_texture = allocator->get_texture(z_buffer_texture_id);
    encoder->write_texture(z_buffer_texture, {}, z_buffer_map.data.data());

    return z_buffer_texture_id;
}

uint64_t RendererD3D9::upload_tiles(const std::vector<TileObjectPrimitive> &tiles,
                                    const std::shared_ptr<CommandEncoder> &encoder) const {
    auto byte_size = sizeof(TileObjectPrimitive) * tiles.size();

    auto tile_vertex_buffer_id = allocator->allocate_buffer(byte_size, BufferType::Vertex, "tile vertex buffer");

    allocator->get_buffer(tile_vertex_buffer_id)->upload_via_mapping(byte_size, 0, tiles.data());

    return tile_vertex_buffer_id;
}

void RendererD3D9::upload_and_draw_tiles(const std::vector<DrawTileBatchD3D9> &tile_batches,
                                         const std::shared_ptr<CommandEncoder> &encoder) {
    if (tile_batches.empty()) {
        if (clear_dest_texture) {
            encoder->begin_render_pass(dest_render_pass_clear, dest_texture, ColorF());
            encoder->end_render_pass();
            clear_dest_texture = false;
        }
        return;
    }

    if (tile_batch_idx + tile_batches.size() > tile_batch_storage_count) {
        update_tile_batch_storage(tile_batch_idx + tile_batches.size());
    }

    // One draw call for each batch.
    for (const auto &batch : tile_batches) {
        uint32_t tile_count = batch.tiles.size();

        // Apply clip paths.
        if (!batch.clips.empty() && tile_count > 0) {
            auto clip_buffer_info = upload_clip_tiles(batch.clips, encoder);
            clip_tiles(clip_buffer_info, encoder);

            clip_buffer_infos.push_back(clip_buffer_info);
        }

        uint64_t tile_vertex_buffer_id = 0;
        uint64_t z_buffer_texture_id = 0;

        if (tile_count > 0) {
            tile_vertex_buffer_id = upload_tiles(batch.tiles, encoder);
            tile_vertex_buffer_ids.push_back(tile_vertex_buffer_id);

            z_buffer_texture_id = upload_z_buffer(batch.z_buffer_data, encoder);
            z_buffer_texture_ids.push_back(z_buffer_texture_id);
        }

        draw_tiles(tile_vertex_buffer_id,
                   tile_count,
                   batch.render_target_id,
                   batch.color_texture_info,
                   z_buffer_texture_id,
                   encoder,
                   tile_descriptor_sets[tile_batch_idx],
                   tile_batch_idx * device->get_aligned_uniform_size(sizeof(TileUniformD3d9)));

        tile_batch_idx++;
    }
}

void RendererD3D9::draw_fills(uint64_t fill_vertex_buffer_id,
                              uint32_t fills_count,
                              const std::shared_ptr<CommandEncoder> &encoder) const {
    FillUniformD3d9 fill_uniform;
    fill_uniform.tile_size = {TILE_WIDTH, TILE_HEIGHT};
    fill_uniform.framebuffer_size = {MASK_FRAMEBUFFER_WIDTH,
                                     (float)(MASK_FRAMEBUFFER_HEIGHT * mask_storage.allocated_page_count)};

    allocator->get_buffer(fill_ub_id)->upload_via_mapping(sizeof(FillUniformD3d9), 0, &fill_uniform);

    encoder->begin_render_pass(mask_render_pass_clear, allocator->get_texture(*mask_storage.texture_id), ColorF());

    encoder->set_viewport({{0, 0}, fill_uniform.framebuffer_size.to_i32()});

    encoder->bind_render_pipeline(fill_pipeline);

    encoder->bind_vertex_buffers(
        {{allocator->get_buffer(quad_vertex_buffer_id), 0}, {allocator->get_buffer(fill_vertex_buffer_id), 0}});

    encoder->bind_descriptor_set(fill_descriptor_set);

    encoder->draw_instanced(6, fills_count);

    encoder->end_render_pass();
}

// Uploads clip tiles from CPU to GPU.
ClipBufferInfo RendererD3D9::upload_clip_tiles(const std::vector<Clip> &clips,
                                               const std::shared_ptr<CommandEncoder> &encoder) const {
    uint32_t clip_count = clips.size();

    auto byte_size = sizeof(Clip) * clip_count;

    auto clip_buffer_id = allocator->allocate_buffer(byte_size, BufferType::Vertex, "clip buffer");

    allocator->get_buffer(clip_buffer_id)->upload_via_mapping(byte_size, 0, clips.data());

    return {clip_buffer_id, clip_count};
}

void RendererD3D9::clip_tiles(const ClipBufferInfo &clip_buffer_info, const std::shared_ptr<CommandEncoder> &encoder) {
    // A temporary mask framebuffer for clipping.
    if (!temp_mask_texture_id) {
        temp_mask_texture_id = std::make_shared<uint64_t>();
        *temp_mask_texture_id = allocator->allocate_texture(
            Vec2I(MASK_FRAMEBUFFER_WIDTH, MASK_FRAMEBUFFER_HEIGHT * mask_storage.allocated_page_count),
            TextureFormat::Rgba16Float,
            "temp mask texture");
    }

    auto temp_mask_texture = allocator->get_texture(*temp_mask_texture_id);

    auto clip_vertex_buffer = allocator->get_buffer(clip_buffer_info.clip_buffer_id);

    tile_clip_copy_descriptor_set->add_or_update({
        Descriptor::sampled(1, allocator->get_texture(*mask_storage.texture_id), get_default_sampler()),
    });

    // Copy out tiles.
    // TODO(pcwalton): Don't do this on GL4.
    {
        encoder->begin_render_pass(mask_render_pass_clear, temp_mask_texture, ColorF());

        encoder->set_viewport({{0, 0}, temp_mask_texture->get_size()});

        encoder->bind_render_pipeline(tile_clip_copy_pipeline);

        encoder->bind_vertex_buffers({{allocator->get_buffer(quad_vertex_buffer_id), 0}, {clip_vertex_buffer, 0}});

        encoder->bind_descriptor_set(tile_clip_copy_descriptor_set);

        // Each clip introduces two instances.
        encoder->draw_instanced(6, clip_buffer_info.clip_count * 2);

        encoder->end_render_pass();
    }

    // Combine clip tiles.
    {
        tile_clip_combine_descriptor_set->add_or_update({
            Descriptor::sampled(1, temp_mask_texture, get_default_sampler()),
        });

        encoder->begin_render_pass(mask_render_pass_load, allocator->get_texture(*mask_storage.texture_id), ColorF());

        encoder->set_viewport({{0, 0}, temp_mask_texture->get_size()});

        encoder->bind_render_pipeline(tile_clip_combine_pipeline);

        encoder->bind_vertex_buffers({{allocator->get_buffer(quad_vertex_buffer_id), 0}, {clip_vertex_buffer, 0}});

        encoder->bind_descriptor_set(tile_clip_combine_descriptor_set);

        encoder->draw_instanced(6, clip_buffer_info.clip_count);

        encoder->end_render_pass();
    }
}

void RendererD3D9::draw_tiles(uint64_t tile_vertex_buffer_id,
                              uint32_t tiles_count,
                              const std::shared_ptr<const RenderTargetId> &render_target_id,
                              const std::shared_ptr<const TileBatchTextureInfo> &color_texture_info,
                              uint64_t z_buffer_texture_id,
                              const std::shared_ptr<CommandEncoder> &encoder,
                              const std::shared_ptr<DescriptorSet> &tile_descriptor_set,
                              uint64_t tile_uniform_offset) {
    std::shared_ptr<Texture> target_texture;
    std::shared_ptr<RenderPass> render_pass;

    // If no specific RenderTarget is given, we render to the dst framebuffer.
    if (render_target_id == nullptr) {
        // Check if we should clear the dst framebuffer.
        render_pass = clear_dest_texture ? dest_render_pass_clear : dest_render_pass_load;

        target_texture = dest_texture;

        // Disable clear for draw calls after this one.
        clear_dest_texture = false;
    }
    // Otherwise, we render to the given render target.
    else {
        // We always clear a render target.
        render_pass = dest_render_pass_clear;

        auto render_target = get_render_target(*render_target_id);
        target_texture = render_target.texture;
    }

    Vec2F target_texture_size = target_texture->get_size().to_f32();

    if (tiles_count == 0) {
        encoder->begin_render_pass(render_pass, target_texture, ColorF());
        encoder->end_render_pass();
        return;
    }

    auto z_buffer_texture = allocator->get_texture(z_buffer_texture_id);
    auto color_texture = allocator->get_texture(dummy_texture_id);

    auto default_sampler = get_default_sampler();
    auto color_texture_sampler = default_sampler;

    // Update uniform buffers.
    {
        TileUniformD3d9 tile_uniform;
        tile_uniform.tile_size = {TILE_WIDTH, TILE_HEIGHT};
        tile_uniform.texture_metadata_size = {TEXTURE_METADATA_TEXTURE_WIDTH, TEXTURE_METADATA_TEXTURE_HEIGHT};
        tile_uniform.mask_texture_size = {MASK_FRAMEBUFFER_WIDTH,
                                          (float)(MASK_FRAMEBUFFER_HEIGHT * mask_storage.allocated_page_count)};

        // Transform matrix (i.e. the model matrix).
        Mat4 model_mat = Mat4(1.f);
        model_mat = model_mat.translate(Vec3F(-1.f, -1.f, 0.f)); // Move to top-left.
        model_mat = model_mat.scale(Vec3F(2.f / target_texture_size.x, 2.f / target_texture_size.y, 1.f));
        tile_uniform.transform = model_mat;

        tile_uniform.framebuffer_size = target_texture_size.to_f32();
        tile_uniform.z_buffer_size = z_buffer_texture->get_size().to_f32();

        if (color_texture_info) {
            if (color_texture_info->raw_texture.expired()) {
                auto color_texture_page = pattern_texture_pages[color_texture_info->page_id];
                if (color_texture_page) {
                    color_texture = allocator->get_texture(color_texture_page->texture_id_);
                    color_texture_sampler = get_or_create_sampler(color_texture_info->sampling_flags);

                    if (color_texture == nullptr) {
                        Logger::error("Failed to obtain color texture!");
                        return;
                    }
                }
            } else {
                color_texture = color_texture_info->raw_texture.lock();
                color_texture_sampler = get_or_create_sampler(color_texture_info->sampling_flags);
            }
        }

        tile_uniform.color_texture_size = color_texture->get_size().to_f32();

        // We don't need to preserve the data until the upload commands are implemented because
        // these uniform buffers are host-visible/coherent.
        allocator->get_buffer(tile_ub_id)
            ->upload_via_mapping(sizeof(TileUniformD3d9), tile_uniform_offset, &tile_uniform);
    }

    // Update descriptor set.
    tile_descriptor_set->add_or_update({
        Descriptor::sampled(0, allocator->get_texture(metadata_texture_id), default_sampler),
        Descriptor::sampled(1, z_buffer_texture, default_sampler),
        Descriptor::uniform(2, allocator->get_buffer(tile_ub_id), tile_uniform_offset, sizeof(TileUniformD3d9)),
        Descriptor::sampled(3, color_texture, color_texture_sampler),
        Descriptor::sampled(4, allocator->get_texture(*mask_storage.texture_id), get_default_sampler()),
    });

    encoder->begin_render_pass(render_pass, target_texture, ColorF());

    encoder->set_viewport({{0, 0}, target_texture_size.to_i32()});

    encoder->bind_render_pipeline(tile_pipeline);

    encoder->bind_vertex_buffers(
        {{allocator->get_buffer(quad_vertex_buffer_id), 0}, {allocator->get_buffer(tile_vertex_buffer_id), 0}});

    encoder->bind_descriptor_set(tile_descriptor_set);

    encoder->draw_instanced(6, tiles_count);

    encoder->end_render_pass();
}

} // namespace Pathfinder
