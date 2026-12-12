#pragma once

#include <cuda_runtime_api.h>
#include <cstring>

namespace Pathfinder {

inline cudaExternalMemory_t import_vulkan_memory_object_from_fd(int fd, unsigned long long size, bool is_dedicated) {
    cudaExternalMemoryHandleDesc desc = {};
    memset(&desc, 0, sizeof(desc));
    desc.type = cudaExternalMemoryHandleTypeOpaqueFd;
    desc.handle.fd = fd;
    desc.size = size;
    if (is_dedicated) {
        desc.flags |= cudaExternalMemoryDedicated;
    }

    cudaExternalMemory_t ext_mem = nullptr;
    cudaImportExternalMemory(&ext_mem, &desc);

    return ext_mem;
}

} // namespace Pathfinder
