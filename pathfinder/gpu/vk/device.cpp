#include "device.h"

#include <memory>

#include "base.h"
#include "buffer.h"
#include "command_encoder.h"
#include "compute_pipeline.h"
#include "debug_marker.h"
#include "descriptor_set.h"
#include "fence.h"
#include "framebuffer.h"
#include "render_pass.h"
#include "render_pipeline.h"
#include "shader_module.h"
#include "swap_chain.h"
#include "texture.h"

namespace Pathfinder {

DeviceVk::DeviceVk(VkInstance vk_instance,
                   VkDevice vk_device,
                   VkPhysicalDevice vk_physical_device,
                   VkQueue vk_graphics_queue,
                   VkQueue vk_present_queue,
                   VkCommandPool vk_command_pool,
                   int frames_in_flight)
    : Device(frames_in_flight), vk_instance_(vk_instance), vk_physical_device_(vk_physical_device),
      vk_device_(vk_device), vk_graphics_queue_(vk_graphics_queue), vk_present_queue_(vk_present_queue),
      vk_command_pool_(vk_command_pool) {
    backend_type = BackendType::Vulkan;

    debug_marker_.setup(vk_instance_);

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk_physical_device, &props);
    min_uniform_alignment_ = props.limits.minUniformBufferOffsetAlignment;

    // Initialize VMA
    VmaVulkanFunctions vulkanFunctions = {};
    vulkanFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vulkanFunctions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    vulkanFunctions.vkGetPhysicalDeviceProperties = vkGetPhysicalDeviceProperties;
    vulkanFunctions.vkGetPhysicalDeviceMemoryProperties = vkGetPhysicalDeviceMemoryProperties;
    vulkanFunctions.vkAllocateMemory = vkAllocateMemory;
    vulkanFunctions.vkFreeMemory = vkFreeMemory;
    vulkanFunctions.vkMapMemory = vkMapMemory;
    vulkanFunctions.vkUnmapMemory = vkUnmapMemory;
    vulkanFunctions.vkFlushMappedMemoryRanges = vkFlushMappedMemoryRanges;
    vulkanFunctions.vkInvalidateMappedMemoryRanges = vkInvalidateMappedMemoryRanges;
    vulkanFunctions.vkBindBufferMemory = vkBindBufferMemory;
    vulkanFunctions.vkBindImageMemory = vkBindImageMemory;
    vulkanFunctions.vkGetBufferMemoryRequirements = vkGetBufferMemoryRequirements;
    vulkanFunctions.vkGetImageMemoryRequirements = vkGetImageMemoryRequirements;
    vulkanFunctions.vkCreateBuffer = vkCreateBuffer;
    vulkanFunctions.vkDestroyBuffer = vkDestroyBuffer;
    vulkanFunctions.vkCreateImage = vkCreateImage;
    vulkanFunctions.vkDestroyImage = vkDestroyImage;
    vulkanFunctions.vkCmdCopyBuffer = vkCmdCopyBuffer;

    VmaAllocatorCreateInfo allocatorCreateInfo = {};
    allocatorCreateInfo.vulkanApiVersion = VK_API_VERSION_1_0;
    allocatorCreateInfo.physicalDevice = vk_physical_device_;
    allocatorCreateInfo.device = vk_device_;
    allocatorCreateInfo.instance = vk_instance_;
    allocatorCreateInfo.pVulkanFunctions = &vulkanFunctions;

    if (vmaCreateAllocator(&allocatorCreateInfo, &vma_allocator_) != VK_SUCCESS) {
        Logger::error("Failed to create VMA Allocator!");
    }
}

DeviceVk::~DeviceVk() {
    // Release all staging buffers cached in base class Device before destroying VMA allocator
    // to prevent VMA_ASSERT_LEAK assertions on un-freed memory blocks.
    staging_buckets_.clear();

    if (vma_allocator_) {
        vmaDestroyAllocator(vma_allocator_);
        vma_allocator_ = VK_NULL_HANDLE;
    }
}

VmaAllocator DeviceVk::get_vma_allocator() const {
    return vma_allocator_;
}

VkDevice DeviceVk::get_device() const {
    return vk_device_;
}

VkPhysicalDevice DeviceVk::get_physical_device() const {
    return vk_physical_device_;
}

VkQueue DeviceVk::get_graphics_queue() const {
    return vk_graphics_queue_;
}

VkQueue DeviceVk::get_present_queue() const {
    return vk_present_queue_;
}

VkCommandPool DeviceVk::get_command_pool() const {
    return vk_command_pool_;
}

std::shared_ptr<DescriptorSetLayout> DeviceVk::create_descriptor_set_layout(
    const std::vector<DescriptorLayout> &descriptors) {
    VkDescriptorSetLayout vk_ds_layout;

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    // Keep VkSampler handles in a pre-reserved vector so pImmutableSamplers pointers remain valid.
    std::vector<VkSampler> immutable_samplers;
    immutable_samplers.reserve(descriptors.size());

    for (auto &d : descriptors) {
        VkDescriptorSetLayoutBinding binding;
        binding.binding = d.binding;
        binding.descriptorCount = 1;
        binding.descriptorType = to_vk_descriptor_type(d.type);
        binding.pImmutableSamplers = nullptr;
        binding.stageFlags = to_vk_shader_stage(d.stage);

        // Vulkan requires immutable samplers in the layout when sampling external YCbCr AHardwareBuffer images.
        if (d.type == DescriptorType::Sampler && d.immutable_sampler) {
            auto sampler_vk = static_cast<SamplerVk *>(d.immutable_sampler.get());
            immutable_samplers.push_back(sampler_vk->get_sampler());
            binding.pImmutableSamplers = &immutable_samplers.back();
        }

        bindings.push_back(binding);
    }

    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = bindings.size();
    layout_info.pBindings = bindings.data();

    VK_CHECK_RESULT(vkCreateDescriptorSetLayout(vk_device_, &layout_info, nullptr, &vk_ds_layout))

    return std::shared_ptr<DescriptorSetLayoutVk>(new DescriptorSetLayoutVk(vk_device_, vk_ds_layout, descriptors));
}

std::shared_ptr<DescriptorSet> DeviceVk::create_descriptor_set(std::shared_ptr<DescriptorSetLayout> layout) {
    return std::shared_ptr<DescriptorSetVk>(new DescriptorSetVk(layout));
}

std::shared_ptr<ShaderModule> DeviceVk::create_shader_module(const std::shared_ptr<Shader> &shader,
                                                             const std::string &label) {
    auto code = shader->get_shader_code({ShaderSourceType::SPIRV, 1, 1});

    if (!code) {
        Logger::error("Failed to find a compatible SPIRV variant in the provided shader binary!");
        return nullptr;
    }

    std::vector<char> source(code->code.begin(), code->code.end());
    return create_shader_module(source, code->stage, label);
}

std::shared_ptr<ShaderModule> DeviceVk::create_shader_module(const std::vector<char> &source_code,
                                                             ShaderStage shader_stage,
                                                             const std::string &label) {
    VkShaderModule vk_shader_module = create_shader_module(source_code);

    auto shader_module = std::shared_ptr<ShaderModuleVk>(new ShaderModuleVk());
    shader_module->vk_shader_module_ = vk_shader_module;
    shader_module->vk_device_ = vk_device_;
    shader_module->label_ = label;

    return shader_module;
}

std::shared_ptr<RenderPipeline> DeviceVk::create_render_pipeline(
    const std::shared_ptr<ShaderModule> &vert_shader_module,
    const std::shared_ptr<ShaderModule> &frag_shader_module,
    const std::vector<VertexInputAttributeDescription> &attribute_descriptions,
    BlendState blend_state,
    const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
    TextureFormat target_format,
    const std::string &label) {
    auto vert_shader_module_vk = (ShaderModuleVk *)vert_shader_module.get();
    auto frag_shader_module_vk = (ShaderModuleVk *)frag_shader_module.get();

    auto render_pipeline_vk =
        std::shared_ptr<RenderPipelineVk>(new RenderPipelineVk(vk_device_, attribute_descriptions, blend_state, label));

    auto render_pass_vk = std::shared_ptr<RenderPassVk>(
        new RenderPassVk(vk_device_, target_format, AttachmentLoadOp::Load, false, label + " pass"));
    render_pipeline_vk->render_pass_vk_ = render_pass_vk;

    auto descriptor_set_layout_vk = (DescriptorSetLayoutVk *)descriptor_set_layout.get();
    auto vk_descriptor_set_layout = descriptor_set_layout_vk->get_vk_layout();

    // Create pipeline layout.
    {
        VkPipelineLayoutCreateInfo pipeline_layout_info{};
        pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipeline_layout_info.setLayoutCount = 1;
        pipeline_layout_info.pSetLayouts = &vk_descriptor_set_layout;
        pipeline_layout_info.pushConstantRangeCount = 0;

        // Create pipeline layout.
        VK_CHECK_RESULT(
            vkCreatePipelineLayout(vk_device_, &pipeline_layout_info, nullptr, &render_pipeline_vk->vk_layout_))
    }

    // Specify shader stages.
    VkPipelineShaderStageCreateInfo vert_shader_stage_info{};
    vert_shader_stage_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vert_shader_stage_info.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vert_shader_stage_info.module = vert_shader_module_vk->get_raw_handle();
    vert_shader_stage_info.pName = "main";

    VkPipelineShaderStageCreateInfo frag_shader_stage_info{};
    frag_shader_stage_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    frag_shader_stage_info.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    frag_shader_stage_info.module = frag_shader_module_vk->get_raw_handle();
    frag_shader_stage_info.pName = "main";

    VkPipelineShaderStageCreateInfo shader_stages[] = {vert_shader_stage_info, frag_shader_stage_info};

    // Set up how to accept vertex data.
    // -----------------------------------------------------
    VkPipelineVertexInputStateCreateInfo vertex_input_info{};
    vertex_input_info.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    int32_t last_binding = -1;
    std::vector<VkVertexInputBindingDescription> binding_descriptions;
    for (auto &d : attribute_descriptions) {
        if (d.binding == last_binding) {
            continue;
        }
        last_binding = d.binding;

        VkVertexInputBindingDescription binding_description{};
        binding_description.binding = d.binding;
        binding_description.stride = d.stride;
        binding_description.inputRate = d.vertex_input_rate == VertexInputRate::Vertex ? VK_VERTEX_INPUT_RATE_VERTEX
                                                                                       : VK_VERTEX_INPUT_RATE_INSTANCE;

        binding_descriptions.push_back(binding_description);
    }

    std::vector<VkVertexInputAttributeDescription> vk_attribute_descriptions;
    uint32_t location = 0;
    for (auto &d : attribute_descriptions) {
        VkVertexInputAttributeDescription attribute_description{};
        attribute_description.binding = d.binding;
        attribute_description.location = location++;
        attribute_description.format = to_vk_format(d.type, d.size);
        attribute_description.offset = d.offset;

        vk_attribute_descriptions.push_back(attribute_description);
    }

    vertex_input_info.vertexBindingDescriptionCount = binding_descriptions.size();
    vertex_input_info.vertexAttributeDescriptionCount = static_cast<uint32_t>(vk_attribute_descriptions.size());
    vertex_input_info.pVertexBindingDescriptions = binding_descriptions.data();
    vertex_input_info.pVertexAttributeDescriptions = vk_attribute_descriptions.data();
    // -----------------------------------------------------

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    input_assembly.primitiveRestartEnable = VK_FALSE;

    // Specify that these states will be dynamic, i.e. not part of pipeline state object.
    std::array<VkDynamicState, 2> dynamics{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};

    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.pDynamicStates = dynamics.data();
    dynamic.dynamicStateCount = dynamics.size();

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    // viewportState.pViewports = &viewport; // We will have dynamic viewport size.
    viewport_state.scissorCount = 1;
    // viewportState.pScissors = &scissor; // We will have dynamic scissor size.

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState color_blend_attachment{};
    color_blend_attachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    color_blend_attachment.blendEnable = VK_FALSE;

    if (blend_state.enabled) {
        color_blend_attachment.blendEnable = VK_TRUE;

        // Need to set blend config if blend is enabled.
        color_blend_attachment.srcColorBlendFactor = to_vk_blend_factor(blend_state.color.src_factor);
        color_blend_attachment.dstColorBlendFactor = to_vk_blend_factor(blend_state.color.dst_factor);
        color_blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        color_blend_attachment.srcAlphaBlendFactor = to_vk_blend_factor(blend_state.alpha.src_factor);
        color_blend_attachment.dstAlphaBlendFactor = to_vk_blend_factor(blend_state.alpha.dst_factor);
        color_blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }

    VkPipelineColorBlendStateCreateInfo color_blending{};
    color_blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blending.logicOpEnable = VK_FALSE;
    color_blending.logicOp = VK_LOGIC_OP_COPY;
    color_blending.attachmentCount = 1;
    color_blending.pAttachments = &color_blend_attachment;
    color_blending.blendConstants[0] = 0.0f;
    color_blending.blendConstants[1] = 0.0f;
    color_blending.blendConstants[2] = 0.0f;
    color_blending.blendConstants[3] = 0.0f;

    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = shader_stages;
    pipeline_info.pVertexInputState = &vertex_input_info;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterizer;
    pipeline_info.pMultisampleState = &multisampling;
    pipeline_info.pColorBlendState = &color_blending;
    pipeline_info.layout = render_pipeline_vk->vk_layout_;
    pipeline_info.renderPass = render_pass_vk->vk_render_pass_;
    pipeline_info.subpass = 0;
    pipeline_info.basePipelineHandle = VK_NULL_HANDLE;
    pipeline_info.pDynamicState = &dynamic; // Make viewport and scissor dynamic.

    // Create pipeline.
    VK_CHECK_RESULT(vkCreateGraphicsPipelines(vk_device_,
                                              VK_NULL_HANDLE,
                                              1,
                                              &pipeline_info,
                                              nullptr,
                                              &render_pipeline_vk->vk_pipeline_))

    debug_marker_.set_object_name(vk_device_,
                                  (uint64_t)render_pipeline_vk->vk_pipeline_,
                                  VK_OBJECT_TYPE_PIPELINE,
                                  label);

    return render_pipeline_vk;
}

std::shared_ptr<ComputePipeline> DeviceVk::create_compute_pipeline(
    const std::shared_ptr<ShaderModule> &comp_shader_module,
    const std::shared_ptr<DescriptorSetLayout> &descriptor_set_layout,
    const std::string &label) {
    auto compute_pipeline_vk = std::shared_ptr<ComputePipelineVk>(new ComputePipelineVk(vk_device_, label));

    auto comp_shader_module_vk = (ShaderModuleVk *)comp_shader_module.get();

    auto descriptor_set_layout_vk = (DescriptorSetLayoutVk *)descriptor_set_layout.get();
    auto vk_descriptor_set_layout = descriptor_set_layout_vk->get_vk_layout();

    // Create pipeline layout.
    {
        VkPipelineLayoutCreateInfo pipeline_layout_info{};
        pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipeline_layout_info.setLayoutCount = 1;
        pipeline_layout_info.pSetLayouts = &vk_descriptor_set_layout;
        pipeline_layout_info.pushConstantRangeCount = 0;

        // Create pipeline layout.
        VK_CHECK_RESULT(
            vkCreatePipelineLayout(vk_device_, &pipeline_layout_info, nullptr, &compute_pipeline_vk->vk_layout_))
    }

    // Specify shader stages.
    VkPipelineShaderStageCreateInfo comp_shader_stage_info{};
    comp_shader_stage_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    comp_shader_stage_info.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    comp_shader_stage_info.module = comp_shader_module_vk->get_raw_handle();
    comp_shader_stage_info.pName = "main";

    VkComputePipelineCreateInfo pipeline_create_info = {};
    pipeline_create_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline_create_info.pNext = nullptr;
    pipeline_create_info.flags = 0;
    pipeline_create_info.stage = comp_shader_stage_info;
    pipeline_create_info.layout = compute_pipeline_vk->vk_layout_;
    pipeline_create_info.basePipelineHandle = VK_NULL_HANDLE;
    pipeline_create_info.basePipelineIndex = 0;

    // Create pipeline.
    VK_CHECK_RESULT(vkCreateComputePipelines(vk_device_,
                                             VK_NULL_HANDLE,
                                             1,
                                             &pipeline_create_info,
                                             nullptr,
                                             &compute_pipeline_vk->vk_pipeline_))

    debug_marker_.set_object_name(vk_device_,
                                  (uint64_t)compute_pipeline_vk->vk_pipeline_,
                                  VK_OBJECT_TYPE_PIPELINE,
                                  label);

    return compute_pipeline_vk;
}

std::shared_ptr<RenderPass> DeviceVk::create_render_pass(TextureFormat format,
                                                         AttachmentLoadOp load_op,
                                                         const std::string &label) {
    auto render_pass_vk = std::shared_ptr<RenderPassVk>(new RenderPassVk(vk_device_, format, load_op, false, label));
    render_pass_vk->label_ = label;

    debug_marker_.set_object_name(vk_device_,
                                  (uint64_t)render_pass_vk->get_vk_render_pass(),
                                  VK_OBJECT_TYPE_RENDER_PASS,
                                  label);

    return render_pass_vk;
}

std::shared_ptr<RenderPass> DeviceVk::create_swap_chain_render_pass(TextureFormat format, AttachmentLoadOp load_op) {
    return std::shared_ptr<RenderPassVk>(new RenderPassVk(vk_device_, format, load_op, true, "Swap chain render pass"));
}

std::shared_ptr<Framebuffer> DeviceVk::create_framebuffer(const std::shared_ptr<RenderPass> &render_pass,
                                                          const std::shared_ptr<Texture> &texture,
                                                          const std::string &label) {
    auto render_pass_vk = static_cast<RenderPassVk *>(render_pass.get());

    auto framebuffer_vk =
        std::shared_ptr<FramebufferVk>(new FramebufferVk(vk_device_, render_pass_vk->vk_render_pass_, texture));

    framebuffer_vk->label_ = label;
    debug_marker_.set_object_name(vk_device_,
                                  (uint64_t)framebuffer_vk->get_vk_handle(),
                                  VK_OBJECT_TYPE_FRAMEBUFFER,
                                  label);

    return framebuffer_vk;
}

std::shared_ptr<Buffer> DeviceVk::create_buffer(const BufferDescriptor &desc, const std::string &label) {
    auto buffer_vk = std::shared_ptr<BufferVk>(new BufferVk(vma_allocator_, vk_device_, desc));

    switch (desc.type) {
        case BufferType::Uniform: {
            create_vk_buffer(desc.size,
                             VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             desc.property,
                             buffer_vk->vk_buffer_,
                             buffer_vk->vma_allocation_);
        } break;
        case BufferType::Vertex: {
            create_vk_buffer(desc.size,
                             VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             desc.property,
                             buffer_vk->vk_buffer_,
                             buffer_vk->vma_allocation_);
        } break;
        case BufferType::Index: {
            create_vk_buffer(desc.size,
                             VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                             desc.property,
                             buffer_vk->vk_buffer_,
                             buffer_vk->vma_allocation_);
        } break;
        case BufferType::Storage: {
            create_vk_buffer(desc.size,
                             VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                             desc.property,
                             buffer_vk->vk_buffer_,
                             buffer_vk->vma_allocation_);
        } break;
        default:
            abort();
    }

    buffer_vk->set_label(label);

    return buffer_vk;
}

std::shared_ptr<Texture> DeviceVk::create_texture(const TextureDescriptor &desc, const std::string &label) {
    auto texture_vk = std::shared_ptr<TextureVk>(new TextureVk(vma_allocator_, vk_device_, desc));

    create_vk_image(desc.size.x,
                    desc.size.y,
                    to_vk_texture_format(desc.format),
                    VK_IMAGE_TILING_OPTIMAL,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_STORAGE_BIT,
                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                    texture_vk->vk_image_,
                    texture_vk->vma_allocation_,
                    texture_vk->memory_size_);

    // Create image view.
    texture_vk->vk_image_view_ =
        create_vk_image_view(texture_vk->vk_image_, to_vk_texture_format(desc.format), VK_IMAGE_ASPECT_COLOR_BIT);

    texture_vk->set_label(label);

    return texture_vk;
}

std::shared_ptr<Sampler> DeviceVk::create_sampler(SamplerDescriptor descriptor) {
    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = to_vk_sampler_filter(descriptor.mag_filter);
    sampler_info.minFilter = to_vk_sampler_filter(descriptor.min_filter);

    // Noteable: It has to be CLAMP_TO_EDGE. Artifacts will show for both REPEAT and MIRRORED_REPEAT.
    sampler_info.addressModeU = to_vk_sampler_address_mode(descriptor.address_mode_u);
    sampler_info.addressModeV = to_vk_sampler_address_mode(descriptor.address_mode_v);
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;

    // Has to be disabled to prevent artifacts.
    sampler_info.anisotropyEnable = VK_FALSE;

    // The borderColor field specifies which color is returned when sampling beyond the image with clamp to border
    // addressing mode.
    sampler_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;

    sampler_info.unnormalizedCoordinates = VK_FALSE;

    sampler_info.compareEnable = VK_FALSE;
    sampler_info.compareOp = VK_COMPARE_OP_ALWAYS;

    // All of these fields apply to mipmapping.
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.mipLodBias = 0.0f;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod = 0.0f;

    VkSampler sampler;
    VK_CHECK_RESULT(vkCreateSampler(vk_device_, &sampler_info, nullptr, &sampler))

    return std::shared_ptr<SamplerVk>(new SamplerVk(descriptor, sampler, vk_device_));
}

std::shared_ptr<CommandEncoder> DeviceVk::create_command_encoder(const std::string &label) {
    // Allocate a command buffer.
    // ----------------------------------------
    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandPool = vk_command_pool_;
    alloc_info.commandBufferCount = 1;

    VkCommandBuffer command_buffer;
    vkAllocateCommandBuffers(vk_device_, &alloc_info, &command_buffer);
    // ----------------------------------------

    auto command_encoder_vk = std::shared_ptr<CommandEncoderVk>(new CommandEncoderVk(command_buffer, this));
    command_encoder_vk->label_ = label;
    command_encoder_vk->device_ = shared_from_this();

    return command_encoder_vk;
}

std::shared_ptr<Fence> DeviceVk::create_fence(const std::string &label) {
    VkFenceCreateInfo fence_info = {};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.pNext = nullptr;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    VkFence fence = VK_NULL_HANDLE;
    const VkResult result = vkCreateFence(vk_device_, &fence_info, nullptr, &fence);

    if (result != VK_SUCCESS) {
        Logger::error("Failed to create fence!");
        return nullptr;
    }

    auto fence_vk = std::shared_ptr<FenceVk>(new FenceVk());
    fence_vk->label = label;
    fence_vk->device = this;
    fence_vk->fence = fence;
    vkResetFences(vk_device_, 1, &fence);

    return fence_vk;
}

std::shared_ptr<Buffer> DeviceVk::create_staging_buffer(size_t size) {
    BufferDescriptor desc;
    desc.type = BufferType::Storage;
    desc.size = size;
    desc.property = MemoryProperty::HostVisibleAndCoherent;
    auto buffer = create_buffer(desc, "Vulkan Staging Buffer");
    auto buffer_vk = (BufferVk *)buffer.get();
    buffer_vk->map();
    return buffer;
}

void *DeviceVk::map_staging(const StagingAllocation &allocation) {
    auto buffer_vk = (BufferVk *)allocation.buffer.get();
    return (uint8_t *)buffer_vk->map() + allocation.offset;
}

void DeviceVk::unmap_staging(const StagingAllocation &allocation) {}

VkShaderModule DeviceVk::create_shader_module(const std::vector<char> &code) {
    VkShaderModuleCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = code.size();
    create_info.pCode = reinterpret_cast<const uint32_t *>(code.data());

    VkShaderModule shader_module;
    VK_CHECK_RESULT(vkCreateShaderModule(vk_device_, &create_info, nullptr, &shader_module))

    return shader_module;
}

void DeviceVk::create_vk_image(uint32_t width,
                               uint32_t height,
                               VkFormat format,
                               VkImageTiling tiling,
                               VkImageUsageFlags usage,
                               VkMemoryPropertyFlags properties,
                               VkImage &image,
                               VmaAllocation &allocation,
                               size_t &memory_size) const {
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.extent.width = width;
    image_info.extent.height = height;
    image_info.extent.depth = 1;
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.format = format;
    image_info.tiling = tiling;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    image_info.usage = usage;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO;
    if (properties & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
        alloc_info.priority = 0.5f;
    }

    VmaAllocationInfo allocation_info{};
    VK_CHECK_RESULT(vmaCreateImage(vma_allocator_, &image_info, &alloc_info, &image, &allocation, &allocation_info))

    memory_size = allocation_info.size;
}

VkImageView DeviceVk::create_vk_image_view(VkImage image, VkFormat format, VkImageAspectFlags aspect_flags) const {
    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = aspect_flags;
    view_info.subresourceRange.baseMipLevel = 0;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.baseArrayLayer = 0;
    view_info.subresourceRange.layerCount = 1;

    VkImageView image_view;
    VK_CHECK_RESULT(vkCreateImageView(vk_device_, &view_info, nullptr, &image_view))

    return image_view;
}

VkSampler DeviceVk::create_vk_sampler() const {
    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;

    // Noteable: It has to be CLAMP_TO_EDGE. Artifacts will show for both REPEAT and MIRRORED_REPEAT.
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    // Has to be disabled to prevent artifacts.
    sampler_info.anisotropyEnable = VK_FALSE;

    // The borderColor field specifies which color is returned when sampling beyond the image with clamp to border
    // addressing mode.
    sampler_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;

    sampler_info.unnormalizedCoordinates = VK_FALSE;

    sampler_info.compareEnable = VK_FALSE;
    sampler_info.compareOp = VK_COMPARE_OP_ALWAYS;

    // All of these fields apply to mipmapping.
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.mipLodBias = 0.0f;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod = 0.0f;

    VkSampler sampler;
    VK_CHECK_RESULT(vkCreateSampler(vk_device_, &sampler_info, nullptr, &sampler))

    return sampler;
}

void DeviceVk::create_vk_buffer(VkDeviceSize size,
                                VkBufferUsageFlags usage,
                                MemoryProperty property,
                                VkBuffer &buffer,
                                VmaAllocation &allocation) {
    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = size;
    buffer_info.usage = usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO;

    if (property == MemoryProperty::HostVisibleAndCoherent) {
        alloc_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }

    VK_CHECK_RESULT(vmaCreateBuffer(vma_allocator_, &buffer_info, &alloc_info, &buffer, &allocation, nullptr))
}

uint32_t DeviceVk::find_memory_type(uint32_t type_filter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties mem_properties;

    // Reports memory information for the specified physical device.
    vkGetPhysicalDeviceMemoryProperties(vk_physical_device_, &mem_properties);

    for (uint32_t i = 0; i < mem_properties.memoryTypeCount; i++) {
        if ((type_filter & (1 << i)) && (mem_properties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }

    throw std::runtime_error("Failed to find suitable memory type!");
}

VkFormat DeviceVk::find_supported_format(const std::vector<VkFormat> &candidates,
                                         VkImageTiling tiling,
                                         VkFormatFeatureFlags features) const {
    for (VkFormat format : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(vk_physical_device_, format, &props);

        if (tiling == VK_IMAGE_TILING_LINEAR && (props.linearTilingFeatures & features) == features) {
            return format;
        }
        if (tiling == VK_IMAGE_TILING_OPTIMAL && (props.optimalTilingFeatures & features) == features) {
            return format;
        }
    }

    throw std::runtime_error("Failed to find supported format!");
}

VkFormat DeviceVk::find_depth_format() const {
    return find_supported_format({VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT},
                                 VK_IMAGE_TILING_OPTIMAL,
                                 VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
}

void DeviceVk::copy_vk_buffer(VkCommandBuffer cmd_buffer,
                              VkBuffer src_buffer,
                              VkBuffer dst_buffer,
                              VkDeviceSize size,
                              VkDeviceSize src_offset,
                              VkDeviceSize dst_offset) const {
    // Send copy command.
    VkBufferCopy copy_region{};
    copy_region.srcOffset = src_offset;
    copy_region.dstOffset = dst_offset;
    copy_region.size = size;

    vkCmdCopyBuffer(cmd_buffer, src_buffer, dst_buffer, 1, &copy_region);
}

void DeviceVk::copy_buffer_to_image(VkCommandBuffer cmd_buffer,
                                    VkBuffer buffer,
                                    VkImage image,
                                    uint32_t width,
                                    uint32_t height) const {
    // Structure specifying a buffer image copy operation.
    VkBufferImageCopy region{};
    region.bufferOffset =
        0; // Offset in bytes from the start of the buffer object where the image data is copied from or to.
    region.bufferRowLength = 0; // Specify in texels a subregion of a larger two- or three-dimensional image in buffer
                                // memory, and control the addressing calculations.
    region.bufferImageHeight = 0;

    // A VkImageSubresourceLayers used to specify the specific image subresources of the image used for the source or
    // destination image data.
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;

    // Selects the initial x, y, z offsets in texels of the subregion of the source or destination image data.
    region.imageOffset = {0, 0, 0};
    // Size in texels of the image to copy in width, height and depth.
    region.imageExtent = {width, height, 1};

    // Copy data from a buffer into an image.
    vkCmdCopyBufferToImage(cmd_buffer, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

void DeviceVk::copy_data_to_mappable_memory(const void *src, VkDeviceMemory buffer_memory, size_t data_size) const {
    void *data;
    vkMapMemory(vk_device_, buffer_memory, 0, data_size, 0, &data);
    memcpy(data, src, data_size);
    vkUnmapMemory(vk_device_, buffer_memory);
}

void DeviceVk::copy_data_from_mappable_memory(void *dst, VkDeviceMemory buffer_memory, size_t data_size) const {
    void *data;
    vkMapMemory(vk_device_, buffer_memory, 0, data_size, 0, &data);
    memcpy(dst, data, data_size);
    vkUnmapMemory(vk_device_, buffer_memory);
}

size_t DeviceVk::get_aligned_uniform_size(size_t original_size) {
    VkDeviceSize aligned_size = (original_size + min_uniform_alignment_ - 1) & ~(min_uniform_alignment_ - 1);
    return aligned_size;
}

void DeviceVk::set_debug_label(const std::shared_ptr<Texture> &texture, const std::string &label) {
    if (!texture) {
        return;
    }

    texture->set_label(label);
    auto texture_vk = (TextureVk *)texture.get();
    debug_marker_.set_object_name(vk_device_, (uint64_t)texture_vk->get_image(), VK_OBJECT_TYPE_IMAGE, label);
}

void DeviceVk::set_debug_label(const std::shared_ptr<Buffer> &buffer, const std::string &label) {
    if (!buffer) {
        return;
    }

    buffer->set_label(label);
    auto buffer_vk = (BufferVk *)buffer.get();
    debug_marker_.set_object_name(vk_device_, (uint64_t)buffer_vk->get_vk_buffer(), VK_OBJECT_TYPE_BUFFER, label);
}

#ifdef PATHFINDER_USE_CUDA
void DeviceVk::create_vk_buffer_external_cuda(VkDeviceSize size,
                                              VkBufferUsageFlags usage,
                                              VkMemoryPropertyFlags properties,
                                              VkBuffer &buffer,
                                              VkDeviceMemory &buffer_memory) {
    if (size == 0) {
        Logger::error("Attempted to allocate an external CUDA buffer of zero size!");
        return;
    }

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = size;
    buffer_info.usage = usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkExternalMemoryBufferCreateInfoKHR ext_buffer_create_info{};
    ext_buffer_create_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO_KHR;
    ext_buffer_create_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR;

    buffer_info.pNext = &ext_buffer_create_info;

    VK_CHECK_RESULT(vkCreateBuffer(vk_device_, &buffer_info, nullptr, &buffer))

    VkMemoryRequirements mem_requirements;
    vkGetBufferMemoryRequirements(vk_device_, buffer, &mem_requirements);

    VkMemoryAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = mem_requirements.size;
    alloc_info.memoryTypeIndex = find_memory_type(mem_requirements.memoryTypeBits, properties);

    VkExportMemoryAllocateInfoKHR export_info{};
    export_info.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO_KHR;
    export_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR;

    alloc_info.pNext = &export_info;

    VK_CHECK_RESULT(vkAllocateMemory(vk_device_, &alloc_info, nullptr, &buffer_memory))

    vkBindBufferMemory(vk_device_, buffer, buffer_memory, 0);
}

std::shared_ptr<Buffer> DeviceVk::create_external_buffer_cuda(const BufferDescriptor &desc, const std::string &label) {
    auto buffer_vk = std::shared_ptr<BufferVk>(new BufferVk(VK_NULL_HANDLE, vk_device_, desc));

    VkBufferUsageFlags usage{};
    switch (desc.type) {
        case BufferType::Uniform:
            usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
            break;
        case BufferType::Vertex:
            usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
            break;
        case BufferType::Index:
            usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
            break;
        case BufferType::Storage:
            usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
            break;
        default:
            abort();
    }

    create_vk_buffer_external_cuda(desc.size,
                                   usage,
                                   to_vk_memory_property(desc.property),
                                   buffer_vk->vk_buffer_,
                                   buffer_vk->vk_device_memory_);

    buffer_vk->set_label(label);

    return buffer_vk;
}

void DeviceVk::create_vk_image_external_cuda(uint32_t width,
                                             uint32_t height,
                                             VkFormat format,
                                             VkImageTiling tiling,
                                             VkImageUsageFlags usage,
                                             VkMemoryPropertyFlags properties,
                                             VkImage &image,
                                             VkDeviceMemory &image_memory,
                                             size_t &mem_size) const {
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = format;
    image_info.extent.width = width;
    image_info.extent.height = height;
    image_info.extent.depth = 1;
    image_info.arrayLayers = 1;
    image_info.mipLevels = 1;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = tiling;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.usage = usage;

    VkExternalMemoryImageCreateInfoKHR ext_image_create_info{};
    ext_image_create_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO_KHR;
    ext_image_create_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR;

    image_info.pNext = &ext_image_create_info;

    VK_CHECK_RESULT(vkCreateImage(vk_device_, &image_info, nullptr, &image))

    VkMemoryRequirements mem_requirements;
    vkGetImageMemoryRequirements(vk_device_, image, &mem_requirements);

    VkMemoryAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = mem_requirements.size;
    alloc_info.memoryTypeIndex = find_memory_type(mem_requirements.memoryTypeBits, properties);

    VkExportMemoryAllocateInfoKHR export_info{};
    export_info.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO_KHR;
    export_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR;

    alloc_info.pNext = &export_info;

    VK_CHECK_RESULT(vkAllocateMemory(vk_device_, &alloc_info, nullptr, &image_memory))
    VK_CHECK_RESULT(vkBindImageMemory(vk_device_, image, image_memory, 0))

    mem_size = mem_requirements.size;
}

std::shared_ptr<Texture> DeviceVk::create_external_texture_cuda(const TextureDescriptor &desc,
                                                                const std::string &label) {
    auto texture_vk = std::shared_ptr<TextureVk>(new TextureVk(VK_NULL_HANDLE, vk_device_, desc));

    size_t mem_size = 0;

    create_vk_image_external_cuda(
        desc.size.x,
        desc.size.y,
        to_vk_texture_format(desc.format),
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_STORAGE_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        texture_vk->vk_image_,
        texture_vk->vk_image_memory_,
        mem_size);

    texture_vk->vk_image_view_ =
        create_vk_image_view(texture_vk->vk_image_, to_vk_texture_format(desc.format), VK_IMAGE_ASPECT_COLOR_BIT);
    texture_vk->memory_size_ = mem_size;
    texture_vk->set_label(label);

    return texture_vk;
}

int DeviceVk::get_memory_handle(VkDeviceMemory memory) {
    int fd = -1;
    VkMemoryGetFdInfoKHR fd_info{};
    fd_info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
    fd_info.memory = memory;
    fd_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR;

    auto func = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(vk_device_, "vkGetMemoryFdKHR");
    if (!func) {
        Logger::error("Failed to locate function vkGetMemoryFdKHR");
        return -1;
    }

    VkResult r = func(vk_device_, &fd_info, &fd);
    if (r != VK_SUCCESS) {
        Logger::error("Failed executing vkGetMemoryFdKHR");
        return -1;
    }

    return fd;
}
#endif

#ifdef PATHFINDER_USE_AHB
void DeviceVk::create_vk_image_external_android(uint32_t width,
                                                uint32_t height,
                                                VkAndroidHardwareBufferFormatPropertiesANDROID &format_info,
                                                VkAndroidHardwareBufferPropertiesANDROID &properties_info,
                                                VkImageUsageFlags usage,
                                                VkImage &image,
                                                VkDeviceMemory &image_memory,
                                                AHardwareBuffer *android_hardware_buffer) {
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.extent = {width, height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.flags = 0u;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    image_info.usage = usage;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkExternalMemoryImageCreateInfo ext_image_create_info{};
    ext_image_create_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext_image_create_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;

    image_info.pNext = &ext_image_create_info;

    VkExternalFormatANDROID external_format{};
    external_format.sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID;
    external_format.externalFormat = format_info.externalFormat;

    if (format_info.format == VK_FORMAT_UNDEFINED) {
        image_info.format = VK_FORMAT_UNDEFINED;
        ext_image_create_info.pNext = &external_format;
    } else {
        image_info.format = format_info.format;
    }

    VK_CHECK_RESULT(vkCreateImage(vk_device_, &image_info, nullptr, &image))

    VkMemoryAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = properties_info.allocationSize;
    alloc_info.memoryTypeIndex = find_memory_type(properties_info.memoryTypeBits, 0);

    VkImportAndroidHardwareBufferInfoANDROID info{};
    info.sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID;
    info.buffer = android_hardware_buffer;

    VkMemoryDedicatedAllocateInfo mem_ded_info{};
    mem_ded_info.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    mem_ded_info.pNext = &info;
    mem_ded_info.image = image;
    mem_ded_info.buffer = VK_NULL_HANDLE;

    alloc_info.pNext = &mem_ded_info;

    VK_CHECK_RESULT(vkAllocateMemory(vk_device_, &alloc_info, nullptr, &image_memory))
    VK_CHECK_RESULT(vkBindImageMemory(vk_device_, image, image_memory, 0))
}

void DeviceVk::create_texture_with_ahardware_buffer(AHardwareBuffer *android_hardware_buffer,
                                                    std::shared_ptr<Texture> &output_texture,
                                                    std::shared_ptr<Sampler> &output_sampler) {
    assert(android_hardware_buffer != nullptr);

    VkAndroidHardwareBufferPropertiesANDROID properties_info{};
    properties_info.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID;

    VkAndroidHardwareBufferFormatPropertiesANDROID format_info{};
    format_info.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID;

    properties_info.pNext = &format_info;

    // Enable device extension VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME first.
    VK_CHECK_RESULT(vkGetAndroidHardwareBufferPropertiesANDROID(vk_device_, android_hardware_buffer, &properties_info))

    AHardwareBuffer_Desc ahb_desc;
    AHardwareBuffer_describe(android_hardware_buffer, &ahb_desc);

    TextureDescriptor desc{};
    desc.size = {static_cast<int32_t>(ahb_desc.width), static_cast<int32_t>(ahb_desc.height)};
    if (ahb_desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) {
        desc.format = TextureFormat::Rgba8Unorm;
    } else {
        desc.format = TextureFormat::External;
    }

    if (ahb_desc.layers != 1) {
        abort();
    }

    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (ahb_desc.usage & AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE) {
        usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    }

    auto texture_vk = std::shared_ptr<TextureVk>(new TextureVk(VK_NULL_HANDLE, vk_device_, desc));

    create_vk_image_external_android(ahb_desc.width,
                                     ahb_desc.height,
                                     format_info,
                                     properties_info,
                                     usage,
                                     texture_vk->vk_image_,
                                     texture_vk->vk_image_memory_,
                                     android_hardware_buffer);

    texture_vk->memory_size_ = properties_info.allocationSize;

    VkImageView vk_image_view = VK_NULL_HANDLE;

    if (format_info.format == VK_FORMAT_UNDEFINED) {
        {
            VkPhysicalDeviceSamplerYcbcrConversionFeatures ycbcr_features{};
            ycbcr_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES;

            VkPhysicalDeviceFeatures2 device_features2{};
            device_features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            device_features2.pNext = &ycbcr_features;

            vkGetPhysicalDeviceFeatures2(vk_physical_device_, &device_features2);

            assert(ycbcr_features.samplerYcbcrConversion == VK_TRUE);
        }

        VkExternalFormatANDROID external_format{};
        external_format.sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID;
        external_format.externalFormat = format_info.externalFormat;

        VkSamplerYcbcrConversion conversion = VK_NULL_HANDLE;
        if (!output_sampler) {
            VkSamplerYcbcrConversionCreateInfo conv_info{};
            conv_info.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO;
            conv_info.pNext = &external_format;
            conv_info.format = VK_FORMAT_UNDEFINED;
            conv_info.ycbcrModel = format_info.suggestedYcbcrModel;
            conv_info.ycbcrRange = format_info.suggestedYcbcrRange;
            conv_info.components = format_info.samplerYcbcrConversionComponents;
            conv_info.xChromaOffset = format_info.suggestedXChromaOffset;
            conv_info.yChromaOffset = format_info.suggestedYChromaOffset;
            conv_info.chromaFilter = VK_FILTER_NEAREST;
            conv_info.forceExplicitReconstruction = VK_FALSE;

            VK_CHECK_RESULT(vkCreateSamplerYcbcrConversion(vk_device_, &conv_info, nullptr, &conversion))
        } else {
            auto sampler_vk = static_cast<SamplerVk *>(output_sampler.get());
            conversion = sampler_vk->ycbcr_conversion_;
        }

        assert(conversion != VK_NULL_HANDLE);

        VkSamplerYcbcrConversionInfo conv_sampler_info{};
        conv_sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO;
        conv_sampler_info.conversion = conversion;

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = texture_vk->vk_image_;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format_info.format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.baseMipLevel = 0;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.baseArrayLayer = 0;
        view_info.subresourceRange.layerCount = 1;
        view_info.pNext = &conv_sampler_info;
        view_info.components = {VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY,
                                VK_COMPONENT_SWIZZLE_IDENTITY};

        VK_CHECK_RESULT(vkCreateImageView(vk_device_, &view_info, nullptr, &vk_image_view))

        if (!output_sampler) {
            VkSamplerCreateInfo sampler_info{};
            sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            sampler_info.pNext = &conv_sampler_info;
            sampler_info.magFilter = VK_FILTER_NEAREST;
            sampler_info.minFilter = VK_FILTER_NEAREST;
            sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sampler_info.mipLodBias = 0.0f;
            sampler_info.anisotropyEnable = VK_FALSE;
            sampler_info.maxAnisotropy = 1.0f;
            sampler_info.compareEnable = VK_FALSE;
            sampler_info.compareOp = VK_COMPARE_OP_NEVER;
            sampler_info.minLod = 0.0f;
            sampler_info.maxLod = 0.0f;
            sampler_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
            sampler_info.unnormalizedCoordinates = VK_FALSE;

            VkSampler vk_sampler;
            VK_CHECK_RESULT(vkCreateSampler(vk_device_, &sampler_info, nullptr, &vk_sampler))

            SamplerDescriptor sampler_desc{SamplerFilter::Nearest,
                                           SamplerFilter::Nearest,
                                           SamplerAddressMode::ClampToEdge,
                                           SamplerAddressMode::ClampToEdge};
            auto sampler_vk = std::shared_ptr<SamplerVk>(new SamplerVk(sampler_desc, vk_sampler, vk_device_));
            sampler_vk->ycbcr_conversion_ = conversion;
            output_sampler = sampler_vk;
        }
    } else {
        vk_image_view = create_vk_image_view(texture_vk->vk_image_, format_info.format, VK_IMAGE_ASPECT_COLOR_BIT);

        if (!output_sampler) {
            SamplerDescriptor sampler_desc{SamplerFilter::Linear,
                                           SamplerFilter::Linear,
                                           SamplerAddressMode::ClampToEdge,
                                           SamplerAddressMode::ClampToEdge};
            output_sampler = create_sampler(sampler_desc);
        }
    }

    texture_vk->vk_image_view_ = vk_image_view;
    output_texture = texture_vk;
}

AHardwareBuffer *DeviceVk::export_texture_as_ahardware_buffer(const std::shared_ptr<Texture> &texture) {
    auto texture_vk = static_cast<TextureVk *>(texture.get());

    VkMemoryGetAndroidHardwareBufferInfoANDROID info{};
    info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_ANDROID_HARDWARE_BUFFER_INFO_ANDROID;
    info.memory = texture_vk->get_vk_device_memory();

    AHardwareBuffer *buffer = nullptr;
    VK_CHECK_RESULT(vkGetMemoryAndroidHardwareBufferANDROID(vk_device_, &info, &buffer))

    return buffer;
}
#endif

} // namespace Pathfinder
