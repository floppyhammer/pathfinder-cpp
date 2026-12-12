cmake_minimum_required(VERSION 3.16)

project(android_demo_vulkan)

find_package(game-activity REQUIRED CONFIG)

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++17 -Wall -DVK_USE_PLATFORM_ANDROID_KHR")

set(PATHFINDER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../..")
include_directories(${PATHFINDER_DIR})

set(PATHFINDER_BACKEND_OPENGL OFF CACHE BOOL "" FORCE)
set(PATHFINDER_BACKEND_VULKAN ON CACHE BOOL "" FORCE)
set(PATHFINDER_FEATURE_AHB ON CACHE BOOL "" FORCE)
add_subdirectory(${PATHFINDER_DIR} pathfinder_build)

link_directories(lib/${ANDROID_ABI})

add_library(${CMAKE_PROJECT_NAME} SHARED
        VulkanMain.cpp
        AndroidMain.cpp
        GameActivitySources.cpp
        decoder.cpp
        image_reader.cpp
        app.cpp)

target_link_libraries(${CMAKE_PROJECT_NAME}
        game-activity::game-activity
        mediandk
        log
        android
        pathfinder)
