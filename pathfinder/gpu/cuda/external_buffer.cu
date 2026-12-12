#include "external_buffer.h"

#include <cassert>
#include <cstdio>
#include <cstring>

#include "../vk/buffer.h"
#include "../vk/device.h"
#include "external_common.h"

namespace Pathfinder {

static void *get_cuda_buffer_from_external_memory(cudaExternalMemory_t ext_mem, size_t size, unsigned int flags) {
    cudaExternalMemoryBufferDesc desc = {};
    desc.offset = 0;
    desc.size = size;
    desc.flags = flags;

    void *buf = nullptr;
    cudaError_t cuda_status = cudaExternalMemoryGetMappedBuffer(&buf, ext_mem, &desc);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaExternalMemoryGetMappedBuffer failed!\n");
        return nullptr;
    }

    return buf;
}

bool CudaExternalBuffer::import(Device *driver, Buffer *buffer) {
    if (imported || !driver || !buffer) {
        return false;
    }

    auto driver_vk = static_cast<DeviceVk *>(driver);
    auto buffer_vk = static_cast<BufferVk *>(buffer);

    file_desc = driver_vk->get_memory_handle(buffer_vk->get_vk_device_memory());
    if (file_desc < 0) {
        return false;
    }

    ext_mem = import_vulkan_memory_object_from_fd(file_desc, buffer_vk->get_size(), true);
    if (!ext_mem) {
        return false;
    }

    buf = get_cuda_buffer_from_external_memory(ext_mem, buffer_vk->get_size(), 0);
    imported = (buf != nullptr);

    return imported;
}

void CudaExternalBuffer::destroy() {
    if (ext_mem) {
        cudaError_t err = cudaDestroyExternalMemory(ext_mem);
        assert(err == cudaSuccess && "Error destroying external memory!");
        ext_mem = nullptr;
    }
    buf = nullptr;
    imported = false;
}

} // namespace Pathfinder
