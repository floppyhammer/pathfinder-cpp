#include "app.h"

#include <cassert>
#include <memory>

#include "image_reader.h"
#include "pathfinder/gpu/shader.h"
#include "pathfinder/gpu/vk/device.h"
#include "pathfinder/gpu/window.h"
#include "pathfinder/shaders/generated/blit_frag_shdbin.h"
#include "pathfinder/shaders/generated/blit_vert_shdbin.h"

using namespace Pathfinder;

App::App(const std::shared_ptr<WindowBuilder> &window_builder, AAssetManager *asset_manager)
    : window_builder_(window_builder) {
    device_ = window_builder_->request_device();
    queue_ = window_builder_->create_queue();

    auto primary_window = window_builder_->get_window(0).lock();
    assert(primary_window != nullptr);
    swap_chain_ = primary_window->get_swap_chain(device_, PresentMode::Fifo);

    // Create a video decoder that outputs decoded frames to an AImageReader / AHardwareBuffer.
    decoder_ = std::make_shared<Decoder>();
    decoder_initialized_ = decoder_->init(asset_manager);
    if (decoder_initialized_) {
        decoder_->seek(0);
    } else {
        // Fallback: allocate a test RGBA8 AHardwareBuffer directly if /sdcard/Movies/test.mp4 is unavailable.
        AHardwareBuffer_Desc desc{};
        desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        desc.width = 128;
        desc.height = 128;
        desc.stride = desc.width;
        desc.layers = 1;
        desc.usage = AHARDWAREBUFFER_USAGE_CPU_READ_NEVER | AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY |
                     AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;

        if (AHardwareBuffer_isSupported(&desc) == 1 && AHardwareBuffer_allocate(&desc, &hardware_buffer_) == 0) {
            void *ptr = nullptr;
            if (AHardwareBuffer_lock(hardware_buffer_, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, -1, nullptr, &ptr) == 0 &&
                ptr != nullptr) {
                auto *pixels = static_cast<uint32_t *>(ptr);
                for (uint32_t y = 0; y < desc.height; ++y) {
                    for (uint32_t x = 0; x < desc.width; ++x) {
                        uint8_t r = static_cast<uint8_t>((x * 255) / desc.width);
                        uint8_t g = static_cast<uint8_t>((y * 255) / desc.height);
                        pixels[y * desc.width + x] = (0xFFu << 24) | (0x80u << 16) | (g << 8) | r;
                    }
                }
                AHardwareBuffer_unlock(hardware_buffer_, nullptr);
            }

            auto device_vk = static_cast<DeviceVk *>(device_.get());
            device_vk->create_texture_with_ahardware_buffer(hardware_buffer_, imported_texture_, sampler_);
        }
    }
}

App::~App() {
    swap_chain_->destroy();
    if (hardware_buffer_) {
        AHardwareBuffer_release(hardware_buffer_);
        hardware_buffer_ = nullptr;
    }
    if (decoder_) {
        decoder_->release();
    }
}

void App::setup() {
    // Set up flip_y uniform buffer required by Pathfinder's built-in blit vertex shader.
    uniform_buffer_ = device_->create_buffer(
        {BufferType::Uniform, 4 * sizeof(float), MemoryProperty::HostVisibleAndCoherent}, "Blit Uniform Buffer");
    float flip_y = 1.0f;
    uniform_buffer_->upload_via_mapping(sizeof(float), 0, &flip_y);

    // Create descriptor set layout with an immutable sampler for the AHardwareBuffer YCbCr texture.
    descriptor_set_layout_ = device_->create_descriptor_set_layout({
        DescriptorLayout{0, ShaderStage::Vertex, DescriptorType::UniformBuffer},
        DescriptorLayout{1, ShaderStage::Fragment, DescriptorType::Sampler, sampler_},
    });

    descriptor_set_ = device_->create_descriptor_set(descriptor_set_layout_);
    descriptor_set_->add_or_update({
        Descriptor::uniform(0, uniform_buffer_),
        Descriptor::sampled(1, imported_texture_, sampler_),
    });

    auto vert_shader = Shader::create_from_shdbin(blit_vert_shdbin, sizeof(blit_vert_shdbin));
    auto frag_shader = Shader::create_from_shdbin(blit_frag_shdbin, sizeof(blit_frag_shdbin));
    auto vert_module = device_->create_shader_module(vert_shader, "Blit Vert");
    auto frag_module = device_->create_shader_module(frag_shader, "Blit Frag");

    graphics_pipeline_ = device_->create_render_pipeline(
        vert_module,
        frag_module,
        {},
        BlendState::from_over(),
        descriptor_set_layout_,
        swap_chain_->get_surface_format(),
        "AHB Blit Pipeline");
}

void App::render() {
    if (decoder_initialized_) {
        decoder_->play();
    }

    if (!swap_chain_->acquire_image()) {
        return;
    }

    if (decoder_initialized_) {
        auto device_vk = static_cast<DeviceVk *>(device_.get());

        // Get latest AHardwareBuffer from the video decoder.
        auto ahb = decoder_->image_reader_->get_latest_buffer();
        if (ahb) {
            device_vk->create_texture_with_ahardware_buffer(ahb, imported_texture_, sampler_);
            if (descriptor_set_) {
                descriptor_set_->add_or_update({
                    Descriptor::sampled(1, imported_texture_, sampler_),
                });
            }
        }
    }

    if (!pipeline_setup_ && imported_texture_) {
        setup();
        pipeline_setup_ = true;
    }

    auto encoder = device_->create_command_encoder("Frame Encoder");

    encoder->begin_render_pass(swap_chain_->get_render_pass(), swap_chain_->get_surface_texture(), ColorF::black());
    encoder->set_viewport(viewport_);

    if (pipeline_setup_) {
        encoder->bind_render_pipeline(graphics_pipeline_);
        encoder->bind_descriptor_set(descriptor_set_);
        encoder->draw(0, 3);
    }

    encoder->end_render_pass();

    swap_chain_->submit(encoder);
    swap_chain_->present();
}

void App::set_viewport(int width, int height) {
    viewport_ = RectI(0, 0, width, height);
}
