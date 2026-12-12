#pragma once

#include <cuda_runtime_api.h>

#include "../device.h"
#include "../texture.h"

namespace Pathfinder {

/// Holds CUDA external memory and mipmapped array imported from a Vulkan DeviceVk texture.
struct CudaExternalTexture {
    cudaExternalMemory_t ext_mem{};
    int file_desc{-1};
    /// CUDA mipmapped array mapped to the underlying Vulkan image memory.
    cudaMipmappedArray_t mipmapped_array{};

    bool imported = false;

    /// Imports the Vulkan texture's opaque FD into CUDA and maps `mipmapped_array`.
    bool import(Device *driver, Texture *texture);

    /// Frees the mapped mipmapped array and destroys the CUDA external memory handle.
    void destroy();
};

} // namespace Pathfinder
