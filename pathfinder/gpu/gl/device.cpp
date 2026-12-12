#include "device.h"

#include "../../common/logger.h"
#include "compute_pipeline.h"
#include "debug_marker.h"
#include "fence.h"
#include "framebuffer.h"
#include "render_pass.h"
#include "render_pipeline.h"
#include "sampler.h"
#include "shader_module.h"

namespace Pathfinder {

DeviceGl::DeviceGl(int frames_in_flight) : Device(frames_in_flight) {
    backend_type = BackendType::Opengl;

    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &min_uniform_alignment_);
}

std::shared_ptr<Framebuffer> DeviceGl::create_framebuffer(const std::shared_ptr<RenderPass> &render_pass,
                                                          const std::shared_ptr<Texture> &texture,
                                                          const std::string &label) {
    std::shared_ptr<FramebufferGl> framebuffer_gl;

    if (texture) {
        framebuffer_gl = std::shared_ptr<FramebufferGl>(new FramebufferGl(texture));
        DebugMarkerGl::label_framebuffer(framebuffer_gl->get_gl_handle(), label);
    } else {
        framebuffer_gl = std::shared_ptr<FramebufferGl>(new FramebufferGl());
    }

    framebuffer_gl->label_ = label;

    return framebuffer_gl;
}

std::shared_ptr<Buffer> DeviceGl::create_buffer(const BufferDescriptor &desc, const std::string &label) {
    auto buffer_gl = std::shared_ptr<BufferGl>(new BufferGl(desc));
    buffer_gl->set_label(label);
    return buffer_gl;
}

std::shared_ptr<Texture> DeviceGl::create_texture(const TextureDescriptor &desc, const std::string &label) {
    auto texture_gl = std::shared_ptr<TextureGl>(new TextureGl(desc));
    texture_gl->set_label(label);
    return texture_gl;
}

std::shared_ptr<Texture> DeviceGl::wrap_texture(uint32_t external_gl_id, const TextureDescriptor &desc) {
    auto texture_gl = std::shared_ptr<TextureGl>(new TextureGl(external_gl_id, desc));
    return texture_gl;
}

#ifdef PATHFINDER_USE_AHB
void DeviceGl::create_texture_with_ahardware_buffer(AHardwareBuffer *android_hardware_buffer,
                                                  int width,
                                                  int height,
                                                  std::shared_ptr<Texture> &output_texture) {
    const char *extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    if (!extensions || strstr(extensions, "GL_OES_EGL_image_external") == nullptr) {
        Logger::error("GL_OES_EGL_image_external is not supported!");
        return;
    }

    assert(android_hardware_buffer != nullptr);

    EGLClientBuffer native_buffer = eglGetNativeClientBufferANDROID(android_hardware_buffer);
    auto egl_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    auto egl_image = eglCreateImageKHR(egl_display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, native_buffer, 0);

    GLuint ext_texture = 0;
    glGenTextures(1, &ext_texture);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, ext_texture);
    glEGLImageTargetTexture2DOES(GL_TEXTURE_EXTERNAL_OES, static_cast<GLeglImageOES>(egl_image));
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);

    gl_check_error("glEGLImageTargetTexture2DOES");

    TextureDescriptor descriptor{};
    descriptor.size = {width, height};
    descriptor.format = TextureFormat::Rgba8Unorm;

    auto gl_texture = std::shared_ptr<TextureGl>(new TextureGl(ext_texture, descriptor));
    gl_texture->wrapped = false;
    gl_texture->target_ = GL_TEXTURE_EXTERNAL_OES;
    gl_texture->egl_image_ = egl_image;

    output_texture = gl_texture;
}
#endif

std::shared_ptr<Sampler> DeviceGl::create_sampler(SamplerDescriptor descriptor) {
    return std::shared_ptr<SamplerGl>(new SamplerGl(descriptor));
}

std::shared_ptr<CommandEncoder> DeviceGl::create_command_encoder(const std::string &label) {
    auto cmd_encoder = std::shared_ptr<CommandEncoderGl>(new CommandEncoderGl());
    cmd_encoder->device_ = shared_from_this();
    return cmd_encoder;
}

std::shared_ptr<RenderPass> DeviceGl::create_render_pass(TextureFormat format,
                                                         AttachmentLoadOp load_op,
                                                         const std::string &label) {
    return std::shared_ptr<RenderPassGl>(new RenderPassGl(load_op, label));
}

std::shared_ptr<RenderPass> DeviceGl::create_swap_chain_render_pass(TextureFormat format, AttachmentLoadOp load_op) {
    return std::shared_ptr<RenderPassGl>(new RenderPassGl(load_op, "Swapchain Render Pass"));
}

std::shared_ptr<ShaderModule> DeviceGl::create_shader_module(const std::shared_ptr<Shader> &shader,
                                                             const std::string &label) {
    // Try to find the best matching shader variant.
    // Order: GLSL 4.5 -> GLSLES 3.1 -> GLSLES 3.0.

#ifndef __ANDROID__
    std::shared_ptr<ShaderCode> code = shader->get_shader_code({ShaderSourceType::GLSL, 4, 5});
#else
    std::shared_ptr<ShaderCode> code = shader->get_shader_code({ShaderSourceType::GLSLES, 3, 1});
    if (!code) {
        code = shader->get_shader_code({ShaderSourceType::GLSLES, 3, 0});
    }
#endif

    if (!code) {
        Logger::error("Failed to find a compatible GLSL variant in the provided shader binary!");
        return nullptr;
    }

    std::vector<char> source(code->code.begin(), code->code.end());
    return std::shared_ptr<ShaderModuleGl>(
        new ShaderModuleGl(source, code->stage, code->texture_binding_map, code->uniform_buffer_binding_map, label));
}

std::shared_ptr<ShaderModule> DeviceGl::create_shader_module(const std::vector<char> &source_code,
                                                             ShaderStage shader_stage,
                                                             const std::string &label) {
    return std::shared_ptr<ShaderModuleGl>(new ShaderModuleGl(source_code, shader_stage, {}, {}, label));
}

std::shared_ptr<RenderPipeline> DeviceGl::create_render_pipeline(
    const std::shared_ptr<ShaderModule> &vert_shader_module,
    const std::shared_ptr<ShaderModule> &frag_shader_module,
    const std::vector<VertexInputAttributeDescription> &attribute_descriptions,
    BlendState blend_state,
    const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
    TextureFormat target_format,
    const std::string &label) {
    return std::shared_ptr<RenderPipelineGl>(
        new RenderPipelineGl(vert_shader_module, frag_shader_module, attribute_descriptions, blend_state, label));
}

std::shared_ptr<DescriptorSetLayout> DeviceGl::create_descriptor_set_layout(
    const std::vector<DescriptorLayout> &descriptors) {
    return std::shared_ptr<DescriptorSetLayout>(new DescriptorSetLayout(descriptors));
}

std::shared_ptr<DescriptorSet> DeviceGl::create_descriptor_set(std::shared_ptr<DescriptorSetLayout> layout) {
    return std::shared_ptr<DescriptorSet>(new DescriptorSet(layout));
}

std::shared_ptr<ComputePipeline> DeviceGl::create_compute_pipeline(
    const std::shared_ptr<ShaderModule> &comp_shader_module,
    const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
    const std::string &label) {
    return std::shared_ptr<ComputePipelineGl>(new ComputePipelineGl(comp_shader_module));
}

std::shared_ptr<Fence> DeviceGl::create_fence(const std::string &label) {
    GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

    auto fence_gl = std::shared_ptr<FenceGl>(new FenceGl());
    fence_gl->label = label;
    fence_gl->fence = fence;

    return fence_gl;
}
std::shared_ptr<Buffer> DeviceGl::create_staging_buffer(size_t size) {
    BufferDescriptor desc;
    desc.type = BufferType::Storage;
    desc.size = size;
    desc.property = MemoryProperty::HostVisibleAndCoherent;
    return create_buffer(desc, "GL Staging Buffer");
}

void *DeviceGl::map_staging(const StagingAllocation &allocation) {
    auto buffer_gl = (BufferGl *)allocation.buffer.get();
    return (uint8_t *)buffer_gl->map() + allocation.offset;
}

void DeviceGl::unmap_staging(const StagingAllocation &allocation) {
    auto buffer_gl = (BufferGl *)allocation.buffer.get();
    buffer_gl->unmap();
}

size_t DeviceGl::get_aligned_uniform_size(size_t original_size) {
    GLint aligned_size = (original_size + min_uniform_alignment_ - 1) & ~(min_uniform_alignment_ - 1);
    return aligned_size;
}

void DeviceGl::set_debug_label(const std::shared_ptr<Texture> &texture, const std::string &label) {
    if (!texture) {
        return;
    }

    texture->set_label(label);
    auto texture_gl = (TextureGl *)texture.get();
    DebugMarkerGl::label_texture(texture_gl->get_texture_id(), label);
}

void DeviceGl::set_debug_label(const std::shared_ptr<Buffer> &buffer, const std::string &label) {
    if (!buffer) {
        return;
    }

    buffer->set_label(label);
    auto buffer_gl = (BufferGl *)buffer.get();
    DebugMarkerGl::label_buffer(buffer_gl->get_handle(), label);
}

} // namespace Pathfinder
