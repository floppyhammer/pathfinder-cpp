cmake_minimum_required(VERSION 3.16)

project(cuda_interoperability CUDA CXX C)

set(CMAKE_CUDA_STANDARD 14)
set(CMAKE_CXX_STANDARD 17)

set(PATHFINDER_BACKEND_OPENGL OFF CACHE BOOL "" FORCE)
set(PATHFINDER_BACKEND_VULKAN ON CACHE BOOL "" FORCE)
set(PATHFINDER_FEATURE_CUDA ON CACHE BOOL "" FORCE)

set(PATHFINDER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_subdirectory(${PATHFINDER_DIR} pathfinder_build)

add_executable(cuda_interoperability
        main.cu)

target_include_directories(cuda_interoperability PRIVATE
        ${PATHFINDER_DIR}
        ${PATHFINDER_DIR}/third_party)

target_link_libraries(cuda_interoperability PRIVATE
        pathfinder
        pathfinder_cuda)

set_target_properties(cuda_interoperability PROPERTIES
        CUDA_SEPARABLE_COMPILATION ON)
