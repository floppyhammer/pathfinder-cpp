#pragma once

#include <cuda_runtime_api.h>

#include "../buffer.h"
#include "../device.h"

namespace Pathfinder {

/// Holds CUDA external memory state imported from a Vulkan DeviceVk buffer.
struct CudaExternalBuffer {
    cudaExternalMemory_t ext_mem{};
    int file_desc{-1};
    /// CUDA device pointer mapped to the underlying Vulkan buffer memory.
    void *buf{nullptr};

    bool imported = false;

    /// Imports the Vulkan buffer's opaque FD into CUDA and maps `buf`.
    bool import(Device *driver, Buffer *buffer);

    /// Releases the imported CUDA external memory handle.
    void destroy();
};

} // namespace Pathfinder
