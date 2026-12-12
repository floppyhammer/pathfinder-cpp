#pragma once

#include <vector>

#include "../../common/logger.h"
#include "../device.h"
#include "buffer.h"
#include "command_encoder.h"
#include "texture.h"

#ifdef PATHFINDER_USE_AHB
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#endif

namespace Pathfinder {

class DeviceGl : public Device {
public:
    DeviceGl(int frames_in_flight);

    std::shared_ptr<Framebuffer> create_framebuffer(const std::shared_ptr<RenderPass> &render_pass,
                                                    const std::shared_ptr<Texture> &texture,
                                                    const std::string &label) override;

    std::shared_ptr<Buffer> create_buffer(const BufferDescriptor &desc, const std::string &label) override;

    std::shared_ptr<Texture> create_texture(const TextureDescriptor &desc, const std::string &label) override;

    std::shared_ptr<Texture> wrap_texture(uint32_t external_gl_id, const TextureDescriptor &desc);

#ifdef PATHFINDER_USE_AHB
    /// Imports an Android AHardwareBuffer into an external GLES texture (GL_TEXTURE_EXTERNAL_OES) via EGLImageKHR.
    void create_texture_with_ahardware_buffer(AHardwareBuffer *android_hardware_buffer,
                                              int width,
                                              int height,
                                              std::shared_ptr<Texture> &output_texture);
#endif

    std::shared_ptr<Sampler> create_sampler(SamplerDescriptor descriptor) override;

    std::shared_ptr<CommandEncoder> create_command_encoder(const std::string &label) override;

    std::shared_ptr<RenderPass> create_render_pass(TextureFormat format,
                                                   AttachmentLoadOp load_op,
                                                   const std::string &label) override;

    std::shared_ptr<RenderPass> create_swap_chain_render_pass(TextureFormat format, AttachmentLoadOp load_op) override;

    std::shared_ptr<DescriptorSetLayout> create_descriptor_set_layout(
        const std::vector<DescriptorLayout> &descriptors) override;

    std::shared_ptr<DescriptorSet> create_descriptor_set(std::shared_ptr<DescriptorSetLayout> layout) override;

    std::shared_ptr<ShaderModule> create_shader_module(const std::shared_ptr<Shader> &shader,
                                                       const std::string &label) override;

    std::shared_ptr<ShaderModule> create_shader_module(const std::vector<char> &source_code,
                                                       ShaderStage shader_stage,
                                                       const std::string &label) override;

    std::shared_ptr<RenderPipeline> create_render_pipeline(
        const std::shared_ptr<ShaderModule> &vert_shader_module,
        const std::shared_ptr<ShaderModule> &frag_shader_module,
        const std::vector<VertexInputAttributeDescription> &attribute_descriptions,
        BlendState blend_state,
        const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
        TextureFormat target_format,
        const std::string &label) override;

    std::shared_ptr<ComputePipeline> create_compute_pipeline(
        const std::shared_ptr<ShaderModule> &comp_shader_module,
        const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
        const std::string &label) override;

    std::shared_ptr<Fence> create_fence(const std::string &label) override;

    void *map_staging(const StagingAllocation &allocation) override;

    void unmap_staging(const StagingAllocation &allocation) override;

    std::shared_ptr<Buffer> create_staging_buffer(size_t size) override;

    size_t get_aligned_uniform_size(size_t original_size) override;

    void set_debug_label(const std::shared_ptr<Texture> &texture, const std::string &label) override;

    void set_debug_label(const std::shared_ptr<Buffer> &buffer, const std::string &label) override;

private:
    GLint min_uniform_alignment_{};
};

} // namespace Pathfinder
