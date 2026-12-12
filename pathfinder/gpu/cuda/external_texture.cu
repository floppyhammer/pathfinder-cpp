#include "external_texture.h"

#include <cassert>
#include <cstdio>
#include <cstring>

#include "../vk/device.h"
#include "../vk/texture.h"
#include "external_common.h"

namespace Pathfinder {

static cudaChannelFormatDesc get_cuda_channel_format_desc_for_vulkan_format(VkFormat format) {
    cudaChannelFormatDesc d;
    memset(&d, 0, sizeof(d));

    switch (format) {
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R8_UINT:
            d.x = 8;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R8_SINT:
            d.x = 8;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R8G8_UINT:
            d.x = 8;
            d.y = 8;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R8G8_SINT:
            d.x = 8;
            d.y = 8;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_R8G8B8A8_UINT:
            d.x = 8;
            d.y = 8;
            d.z = 8;
            d.w = 8;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R8G8B8A8_SINT:
            d.x = 8;
            d.y = 8;
            d.z = 8;
            d.w = 8;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R16_UINT:
            d.x = 16;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R16_SINT:
            d.x = 16;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R16G16_UINT:
            d.x = 16;
            d.y = 16;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R16G16_SINT:
            d.x = 16;
            d.y = 16;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R16G16B16A16_UINT:
            d.x = 16;
            d.y = 16;
            d.z = 16;
            d.w = 16;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R16G16B16A16_SINT:
            d.x = 16;
            d.y = 16;
            d.z = 16;
            d.w = 16;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R16G16B16A16_SFLOAT:
            d.x = 16;
            d.y = 16;
            d.z = 16;
            d.w = 16;
            d.f = cudaChannelFormatKindFloat;
            break;
        case VK_FORMAT_R32_UINT:
            d.x = 32;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R32_SINT:
            d.x = 32;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R32_SFLOAT:
            d.x = 32;
            d.f = cudaChannelFormatKindFloat;
            break;
        case VK_FORMAT_R32G32_UINT:
            d.x = 32;
            d.y = 32;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R32G32_SINT:
            d.x = 32;
            d.y = 32;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R32G32_SFLOAT:
            d.x = 32;
            d.y = 32;
            d.f = cudaChannelFormatKindFloat;
            break;
        case VK_FORMAT_R32G32B32A32_UINT:
            d.x = 32;
            d.y = 32;
            d.z = 32;
            d.w = 32;
            d.f = cudaChannelFormatKindUnsigned;
            break;
        case VK_FORMAT_R32G32B32A32_SINT:
            d.x = 32;
            d.y = 32;
            d.z = 32;
            d.w = 32;
            d.f = cudaChannelFormatKindSigned;
            break;
        case VK_FORMAT_R32G32B32A32_SFLOAT:
            d.x = 32;
            d.y = 32;
            d.z = 32;
            d.w = 32;
            d.f = cudaChannelFormatKindFloat;
            break;
        default:
            assert(0);
    }

    return d;
}

static cudaExtent get_cuda_extent_for_vulkan_extent(VkExtent3D vk_ext,
                                                    uint32_t array_layers,
                                                    VkImageViewType vk_image_view_type) {
    cudaExtent e = {0, 0, 0};

    switch (vk_image_view_type) {
        case VK_IMAGE_VIEW_TYPE_1D:
            e.width = vk_ext.width;
            break;
        case VK_IMAGE_VIEW_TYPE_2D:
            e.width = vk_ext.width;
            e.height = vk_ext.height;
            break;
        case VK_IMAGE_VIEW_TYPE_3D:
            e.width = vk_ext.width;
            e.height = vk_ext.height;
            e.depth = vk_ext.depth;
            break;
        case VK_IMAGE_VIEW_TYPE_CUBE:
        case VK_IMAGE_VIEW_TYPE_2D_ARRAY:
        case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY:
            e.width = vk_ext.width;
            e.height = vk_ext.height;
            e.depth = array_layers;
            break;
        case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
            e.width = vk_ext.width;
            e.depth = array_layers;
            break;
        default:
            assert(0);
    }
    return e;
}

static unsigned int get_cuda_mipmapped_array_flags_for_vulkan_image(VkImageViewType vk_image_view_type,
                                                                    VkImageUsageFlags vk_image_usage_flags,
                                                                    bool allow_surface_load_store) {
    unsigned int flags = 0;
    switch (vk_image_view_type) {
        case VK_IMAGE_VIEW_TYPE_CUBE:
            flags |= cudaArrayCubemap;
            break;
        case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY:
            flags |= cudaArrayCubemap | cudaArrayLayered;
            break;
        case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
        case VK_IMAGE_VIEW_TYPE_2D_ARRAY:
            flags |= cudaArrayLayered;
            break;
        case VK_IMAGE_VIEW_TYPE_2D:
            flags |= cudaArrayDefault;
            break;
        default:
            break;
    }
    if (vk_image_usage_flags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) {
        flags |= cudaArrayColorAttachment;
    }
    if (allow_surface_load_store) {
        flags |= cudaArraySurfaceLoadStore;
    }
    return flags;
}

static cudaMipmappedArray_t get_cuda_array_from_external_memory(cudaExternalMemory_t ext_mem,
                                                                const cudaChannelFormatDesc &format_desc,
                                                                const cudaExtent &extent,
                                                                unsigned int flags) {
    cudaMipmappedArray_t mipmapped_array = nullptr;

    cudaExternalMemoryMipmappedArrayDesc desc = {};
    desc.offset = 0;
    desc.formatDesc = format_desc;
    desc.extent = extent;
    desc.flags = flags;
    desc.numLevels = 1;

    cudaError_t cuda_status = cudaExternalMemoryGetMappedMipmappedArray(&mipmapped_array, ext_mem, &desc);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaExternalMemoryGetMappedMipmappedArray failed!\n");
        return nullptr;
    }

    return mipmapped_array;
}

bool CudaExternalTexture::import(Device *driver, Texture *texture) {
    if (imported || !driver || !texture) {
        return false;
    }

    auto driver_vk = static_cast<DeviceVk *>(driver);
    auto texture_vk = static_cast<TextureVk *>(texture);

    file_desc = driver_vk->get_memory_handle(texture_vk->get_vk_device_memory());
    if (file_desc < 0) {
        return false;
    }

    ext_mem = import_vulkan_memory_object_from_fd(file_desc, texture_vk->get_vk_memory_size(), true);
    if (!ext_mem) {
        return false;
    }

    cudaChannelFormatDesc format_desc =
        get_cuda_channel_format_desc_for_vulkan_format(to_vk_texture_format(texture->get_format()));

    cudaExtent extent = get_cuda_extent_for_vulkan_extent(
        VkExtent3D{static_cast<uint32_t>(texture->get_size().x), static_cast<uint32_t>(texture->get_size().y), 0},
        1,
        VK_IMAGE_VIEW_TYPE_2D);

    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    unsigned int flags = get_cuda_mipmapped_array_flags_for_vulkan_image(VK_IMAGE_VIEW_TYPE_2D, usage, true);

    mipmapped_array = get_cuda_array_from_external_memory(ext_mem, format_desc, extent, flags);
    imported = (mipmapped_array != nullptr);

    return imported;
}

void CudaExternalTexture::destroy() {
    if (mipmapped_array) {
        cudaFreeMipmappedArray(mipmapped_array);
        mipmapped_array = nullptr;
    }
    if (ext_mem) {
        cudaError_t err = cudaDestroyExternalMemory(ext_mem);
        assert(err == cudaSuccess && "Error destroying external memory!");
        ext_mem = nullptr;
    }
    imported = false;
}

} // namespace Pathfinder
