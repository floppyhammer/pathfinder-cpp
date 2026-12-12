cmake_minimum_required(VERSION 3.16)

project(pathfinder_cuda CUDA)

set(CMAKE_CUDA_STANDARD 14)

add_library(pathfinder_cuda STATIC
        external_texture.cu
        external_buffer.cu
        external_common.h
        external_buffer.h
        external_texture.h)

target_include_directories(pathfinder_cuda PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../../..
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party)

target_link_libraries(pathfinder_cuda PUBLIC volk)
