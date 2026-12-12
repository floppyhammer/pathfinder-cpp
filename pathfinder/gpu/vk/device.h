#pragma once

#include "../base.h"
#include "../device.h"
#include "debug_marker.h"
#include "render_pass.h"
#include "vma_header.h"

#ifdef PATHFINDER_USE_AHB
#include <android/hardware_buffer.h>
#endif

namespace Pathfinder {
class Fence;

class DeviceVk : public Device {
    friend class WindowVk;
    friend class SwapChainVk;
    friend class WindowBuilderVk;

public:
    DeviceVk(VkInstance vk_instance,
             VkDevice vk_device,
             VkPhysicalDevice vk_physical_device,
             VkQueue vk_graphics_queue,
             VkQueue vk_present_queue,
             VkCommandPool vk_command_pool,
             int frames_in_flight);

    ~DeviceVk() override;

    std::shared_ptr<RenderPass> create_render_pass(TextureFormat format,
                                                   AttachmentLoadOp load_op,
                                                   const std::string &label) override;

    std::shared_ptr<RenderPass> create_swap_chain_render_pass(TextureFormat format, AttachmentLoadOp load_op) override;

    std::shared_ptr<Framebuffer> create_framebuffer(const std::shared_ptr<RenderPass> &render_pass,
                                                    const std::shared_ptr<Texture> &texture,
                                                    const std::string &label) override;

    std::shared_ptr<Buffer> create_buffer(const BufferDescriptor &desc, const std::string &label) override;

    std::shared_ptr<Texture> create_texture(const TextureDescriptor &desc, const std::string &label) override;

    std::shared_ptr<Sampler> create_sampler(SamplerDescriptor descriptor) override;

    std::shared_ptr<CommandEncoder> create_command_encoder(const std::string &label) override;

    std::shared_ptr<DescriptorSetLayout> create_descriptor_set_layout(
        const std::vector<DescriptorLayout> &_descriptors) override;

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

    VkDevice get_device() const;

    VkPhysicalDevice get_physical_device() const;

    VkQueue get_graphics_queue() const;

    VkQueue get_present_queue() const;

    VkCommandPool get_command_pool() const;

    VmaAllocator get_vma_allocator() const;

    uint32_t find_memory_type(uint32_t type_filter, VkMemoryPropertyFlags properties) const;

    void create_vk_buffer(VkDeviceSize size,
                          VkBufferUsageFlags usage,
                          MemoryProperty property,
                          VkBuffer &buffer,
                          VmaAllocation &allocation);

    void copy_data_to_mappable_memory(const void *src, VkDeviceMemory buffer_memory, size_t data_size) const;

    void copy_data_from_mappable_memory(void *dst, VkDeviceMemory buffer_memory, size_t data_size) const;

    void copy_vk_buffer(VkCommandBuffer command_buffer,
                        VkBuffer src_buffer,
                        VkBuffer dst_buffer,
                        VkDeviceSize size,
                        VkDeviceSize src_offset = 0,
                        VkDeviceSize dst_offset = 0) const;

    size_t get_aligned_uniform_size(size_t original_size) override;

    DebugMarkerVk &get_debug_marker() {
        return debug_marker_;
    }

    void set_debug_label(const std::shared_ptr<Texture> &texture, const std::string &label) override;

    void set_debug_label(const std::shared_ptr<Buffer> &buffer, const std::string &label) override;

#ifdef PATHFINDER_USE_CUDA
    /// Exports an opaque POSIX file descriptor for a Vulkan device memory object so CUDA can import it.
    int get_memory_handle(VkDeviceMemory memory);

    /// Creates a Vulkan buffer backed by exportable external memory for CUDA interoperability.
    std::shared_ptr<Buffer> create_external_buffer_cuda(const BufferDescriptor &desc, const std::string &label = "");

    /// Creates a Vulkan 2D texture backed by exportable external memory for CUDA interoperability.
    std::shared_ptr<Texture> create_external_texture_cuda(const TextureDescriptor &desc, const std::string &label = "");
#endif

#ifdef PATHFINDER_USE_AHB
    /// Imports an Android AHardwareBuffer as a Vulkan texture (and creates a YCbCr sampler if needed).
    void create_texture_with_ahardware_buffer(AHardwareBuffer *android_hardware_buffer,
                                              std::shared_ptr<Texture> &output_texture,
                                              std::shared_ptr<Sampler> &output_sampler);

    /// Exports the Vulkan device memory backing a texture as an Android AHardwareBuffer.
    AHardwareBuffer *export_texture_as_ahardware_buffer(const std::shared_ptr<Texture> &texture);
#endif

private:
    VkInstance vk_instance_{};

    /// The graphics card that we'll end up selecting will be stored in a VkPhysicalDevice handle.
    VkPhysicalDevice vk_physical_device_{};

    VkDevice vk_device_{};

    VkQueue vk_graphics_queue_{};

    VkQueue vk_present_queue_{};

    VkCommandPool vk_command_pool_{};

    VmaAllocator vma_allocator_{VK_NULL_HANDLE};

    VkDeviceSize min_uniform_alignment_{};

    DebugMarkerVk debug_marker_;

    VkShaderModule create_shader_module(const std::vector<char> &code);

    void create_vk_image(uint32_t width,
                         uint32_t height,
                         VkFormat format,
                         VkImageTiling tiling,
                         VkImageUsageFlags usage,
                         VkMemoryPropertyFlags properties,
                         VkImage &image,
                         VmaAllocation &allocation,
                         size_t &memory_size) const;

    VkImageView create_vk_image_view(VkImage image, VkFormat format, VkImageAspectFlags aspect_flags) const;

    VkSampler create_vk_sampler() const;

    VkFormat find_supported_format(const std::vector<VkFormat> &candidates,
                                   VkImageTiling tiling,
                                   VkFormatFeatureFlags features) const;

    VkFormat find_depth_format() const;

    void copy_buffer_to_image(VkCommandBuffer command_buffer,
                              VkBuffer buffer,
                              VkImage image,
                              uint32_t width,
                              uint32_t height) const;

#ifdef PATHFINDER_USE_CUDA
    void create_vk_buffer_external_cuda(VkDeviceSize size,
                                        VkBufferUsageFlags usage,
                                        VkMemoryPropertyFlags properties,
                                        VkBuffer &buffer,
                                        VkDeviceMemory &buffer_memory);

    void create_vk_image_external_cuda(uint32_t width,
                                       uint32_t height,
                                       VkFormat format,
                                       VkImageTiling tiling,
                                       VkImageUsageFlags usage,
                                       VkMemoryPropertyFlags properties,
                                       VkImage &image,
                                       VkDeviceMemory &image_memory,
                                       size_t &mem_size) const;
#endif

#ifdef PATHFINDER_USE_AHB
    void create_vk_image_external_android(uint32_t width,
                                          uint32_t height,
                                          VkAndroidHardwareBufferFormatPropertiesANDROID &format_info,
                                          VkAndroidHardwareBufferPropertiesANDROID &properties_info,
                                          VkImageUsageFlags usage,
                                          VkImage &image,
                                          VkDeviceMemory &image_memory,
                                          AHardwareBuffer *android_hardware_buffer);
#endif
};

} // namespace Pathfinder
