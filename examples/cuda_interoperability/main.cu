#include <cuda_runtime.h>
#include <device_launch_parameters.h>
#include <driver_types.h>

#include <cstdio>
#include <memory>
#include <vector>

#include "pathfinder/gpu/cuda/external_buffer.h"
#include "pathfinder/gpu/cuda/external_texture.h"
#include "pathfinder/gpu/vk/device.h"
#include "pathfinder/gpu/vk/texture.h"
#include "pathfinder/gpu/window_builder.h"

using namespace Pathfinder;

cudaError_t addWithCuda(int *c, const int *a, const int *b, const int *d_a_external, unsigned int size);

__global__ void addKernel(int *c, const int *a, const int *b) {
    int i = threadIdx.x;
    c[i] = a[i] + b[i];
}

int main() {
    auto window_builder = WindowBuilder::new_impl(BackendType::Vulkan, Vec2I{640, 480});
    auto device = window_builder->request_device();
    auto queue = window_builder->create_queue();
    auto device_vk = static_cast<DeviceVk *>(device.get());

    // Create an external Vulkan texture and import it into CUDA.
    TextureDescriptor texture_desc{Vec2I{200, 100}, TextureFormat::Rgba8Unorm};
    auto texture = device_vk->create_external_texture_cuda(texture_desc, "CUDA External Texture");

    auto ext_texture = std::make_shared<CudaExternalTexture>();
    ext_texture->import(device.get(), texture.get());

    // Create an external Vulkan storage buffer, upload initial data, and import it into CUDA.
    BufferDescriptor buffer_desc{BufferType::Storage, 5 * sizeof(int), MemoryProperty::DeviceLocal};
    auto buffer = device_vk->create_external_buffer_cuda(buffer_desc, "CUDA External Buffer");

    std::vector<int> buffer_content = {1, 2, 3, 4, 5};
    auto encoder = device->create_command_encoder("Upload Buffer");
    encoder->write_buffer(buffer, 0, static_cast<uint32_t>(buffer_content.size() * sizeof(int)), buffer_content.data());
    auto fence = device->create_fence("Upload Fence");
    queue->submit(encoder, fence);
    queue->wait_idle();

    auto ext_buffer = std::make_shared<CudaExternalBuffer>();
    ext_buffer->import(device.get(), buffer.get());

    const int array_size = 5;
    const int a[array_size] = {1, 2, 3, 4, 5};
    const int b[array_size] = {10, 20, 30, 40, 50};
    int c[array_size] = {0};

    // Add vectors in parallel using the Vulkan-backed CUDA buffer as input `a`.
    cudaError_t cuda_status = addWithCuda(c, a, b, static_cast<const int *>(ext_buffer->buf), array_size);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "addWithCuda failed!\n");
        return 1;
    }

    printf("{1,2,3,4,5} + {10,20,30,40,50} = {%d,%d,%d,%d,%d}\n", c[0], c[1], c[2], c[3], c[4]);

    ext_texture->destroy();
    ext_buffer->destroy();

    // cudaDeviceReset must be called before exiting in order for profiling and
    // tracing tools such as Nsight and Visual Profiler to show complete traces.
    cuda_status = cudaDeviceReset();
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaDeviceReset failed!\n");
        return 1;
    }

    return 0;
}

cudaError_t addWithCuda(int *c, const int *a, const int *b, const int *d_a_external, unsigned int size) {
    int *dev_a = nullptr;
    int *dev_b = nullptr;
    int *dev_c = nullptr;
    cudaError_t cuda_status;

    cuda_status = cudaSetDevice(0);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaSetDevice failed! Do you have a CUDA-capable GPU installed?\n");
        goto Error;
    }

    cuda_status = cudaMalloc((void **)&dev_c, size * sizeof(int));
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMalloc failed!\n");
        goto Error;
    }

    cuda_status = cudaMalloc((void **)&dev_a, size * sizeof(int));
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMalloc failed!\n");
        goto Error;
    }

    cuda_status = cudaMalloc((void **)&dev_b, size * sizeof(int));
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMalloc failed!\n");
        goto Error;
    }

    cuda_status = cudaMemcpy(dev_a, a, size * sizeof(int), cudaMemcpyHostToDevice);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMemcpy failed!\n");
        goto Error;
    }

    cuda_status = cudaMemcpy(dev_b, b, size * sizeof(int), cudaMemcpyHostToDevice);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMemcpy failed!\n");
        goto Error;
    }

    addKernel<<<1, size>>>(dev_c, d_a_external, dev_b);

    cuda_status = cudaGetLastError();
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "addKernel launch failed: %s\n", cudaGetErrorString(cuda_status));
        goto Error;
    }

    cuda_status = cudaDeviceSynchronize();
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaDeviceSynchronize returned error code %d after launching addKernel!\n", cuda_status);
        goto Error;
    }

    cuda_status = cudaMemcpy(c, dev_c, size * sizeof(int), cudaMemcpyDeviceToHost);
    if (cuda_status != cudaSuccess) {
        fprintf(stderr, "cudaMemcpy failed!\n");
        goto Error;
    }

Error:
    cudaFree(dev_c);
    cudaFree(dev_a);
    cudaFree(dev_b);

    return cuda_status;
}
