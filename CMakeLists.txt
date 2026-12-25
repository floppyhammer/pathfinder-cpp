cmake_minimum_required(VERSION 3.16)

project(pathfinder
        VERSION 0.1.0
        LANGUAGES C CXX)

# Set binary output directory.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# Options.
option(PATHFINDER_BACKEND_OPENGL "Enable OpenGL backend" ON)
option(PATHFINDER_BACKEND_VULKAN "Enable Vulkan backend" ON)
option(PATHFINDER_BACKEND_METAL "Enable Metal backend" OFF)
option(PATHFINDER_BUILD_DEMO "Build demo" OFF)
option(PATHFINDER_ENABLE_COMPUTE "Enable COMPUTE render mode" ON)
option(PATHFINDER_RUNTIME_SHADER_COMPLICATION "Compile shaders at runtime using SPV" OFF)
option(PATHFINDER_BUILD_SHADER_GENERATOR "Shader generator" OFF)
option(PATHFINDER_WINDOW "Shipping a window builder" ON)
option(PATHFINDER_FEATURE_CUDA "Build with CUDA support" OFF)
option(PATHFINDER_FEATURE_AHB "Build with AHardwareBuffer support" OFF)

# Identify Linux.
if (UNIX AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
    set(LINUX ON)
endif ()

# Detect Raspberry Pi on native Linux.
set(_PF_DETECTED_RPI OFF)
if (LINUX AND NOT CMAKE_CROSSCOMPILING AND EXISTS "/proc/device-tree/model")
    file(READ "/proc/device-tree/model" _PF_DEVICE_MODEL)
    string(STRIP "${_PF_DEVICE_MODEL}" _PF_DEVICE_MODEL)
    if (_PF_DEVICE_MODEL MATCHES "Raspberry Pi")
        set(_PF_DETECTED_RPI ON)
        message(STATUS "[Pathfinder] Detected Raspberry Pi: ${_PF_DEVICE_MODEL}")
    endif ()
endif ()

option(PATHFINDER_RASPBERRY_PI "Enable Raspberry Pi workarounds" ${_PF_DETECTED_RPI})

set(_PF_DEFAULT_GLES OFF)
if (ANDROID OR EMSCRIPTEN OR _PF_DETECTED_RPI)
    set(_PF_DEFAULT_GLES ON)
endif ()
option(PATHFINDER_USE_GLES "Use OpenGL ES instead of desktop OpenGL" ${_PF_DEFAULT_GLES})

# Should handle EMSCRIPTEN before other platforms.
if (EMSCRIPTEN)
    message(STATUS "[Pathfinder] Build for Web")

    set(PATHFINDER_BACKEND_OPENGL ON)
    # No Vulkan support for web.
    set(PATHFINDER_BACKEND_VULKAN OFF)
    # No compute shader for web.
    set(PATHFINDER_ENABLE_COMPUTE OFF)
elseif (APPLE)
    # No GL support for Mac.
    set(PATHFINDER_BACKEND_OPENGL OFF)
    set(PATHFINDER_BACKEND_VULKAN OFF)
    set(PATHFINDER_BACKEND_METAL ON)

    enable_language(OBJC OBJCXX)
endif ()

add_subdirectory(pathfinder)

target_compile_features(pathfinder PUBLIC cxx_std_17)

if (MSVC)
    target_compile_options(pathfinder PUBLIC "/utf-8")
endif ()

if (EMSCRIPTEN)
    # Do nothing
elseif (APPLE)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_SIMD)
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|i386")
        target_compile_options(pathfinder PUBLIC -msse4.1)
    endif ()
elseif (LINUX)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_SIMD)
    if (NOT CMAKE_SYSTEM_PROCESSOR MATCHES "arm|aarch64")
        target_compile_options(pathfinder PUBLIC -msse4.1)
    endif ()
elseif (ANDROID)
    if (ANDROID_ABI MATCHES "^(x86|x86_64)$")
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_SIMD)
        target_compile_options(pathfinder PUBLIC -msse4.1)
    elseif (ANDROID_ABI STREQUAL "arm64-v8a")
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_SIMD)
    endif ()
else ()
    if (NOT CMAKE_SYSTEM_PROCESSOR MATCHES "ARM|ARM64|aarch64")
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_SIMD)
    endif ()
endif ()

if (PATHFINDER_ENABLE_COMPUTE)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_ENABLE_COMPUTE)
endif ()

if (PATHFINDER_BACKEND_VULKAN)
    message(STATUS "[Pathfinder] Enabled Vulkan backend")

    # Load Vulkan dynamically
    if (ANDROID)
        # Prevent crash at vkCreateAndroidSurfaceKHR.
        set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_ANDROID_KHR)
    endif ()

    add_subdirectory("third_party/volk")
    target_link_libraries(pathfinder PUBLIC volk)

    target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_VULKAN)

    # Enable this for Vulkan 1.3 and higher on macOS.
    if (APPLE)
        target_compile_definitions(pathfinder PRIVATE PATHFINDER_VKB_ENABLE_PORTABILITY)
    endif ()
else ()
    message(STATUS "[Pathfinder] Disabled Vulkan backend")
endif ()

if (PATHFINDER_BACKEND_OPENGL)
    message(STATUS "[Pathfinder] Enabled OpenGL backend")

    # Don't use add_compile_definitions, which doesn't propagate to parent projects.
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_OPENGL)

    if (PATHFINDER_USE_GLES)
        message(STATUS "[Pathfinder] Using OpenGL ES")
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_GLES)
    else ()
        message(STATUS "[Pathfinder] Using Desktop OpenGL")
    endif ()
else ()
    message(STATUS "[Pathfinder] Disabled OpenGL backend")
endif ()

if (PATHFINDER_RASPBERRY_PI)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_RASPBERRY_PI)
endif ()

if (PATHFINDER_BACKEND_METAL)
    message(STATUS "[Pathfinder] Enabled Metal backend")

    target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_METAL)

    # Config ARC.
    target_compile_options(pathfinder PRIVATE
            $<$<COMPILE_LANGUAGE:OBJC,OBJCXX>:-fobjc-arc>
    )
    set_target_properties(pathfinder PROPERTIES XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES")

    target_link_libraries(pathfinder PUBLIC "-framework Metal" "-framework QuartzCore" "-framework MetalKit")

    if (PATHFINDER_WINDOW)
        target_link_libraries(pathfinder PUBLIC "-framework Cocoa")
    endif ()
else ()
    message(STATUS "[Pathfinder] Disabled Metal backend")
endif ()

# Include third_party headers.
target_include_directories(pathfinder PUBLIC "third_party" "third_party/glad/include")

# We don't need GLFW on Android, and Emscripten has its own version of GLFW.
if ((WIN32 OR LINUX OR APPLE) AND NOT (EMSCRIPTEN OR ANDROID) AND PATHFINDER_WINDOW)
    add_subdirectory("third_party/glfw")
    target_include_directories(pathfinder PUBLIC "third_party/glfw/include")
    target_link_libraries(pathfinder PUBLIC glfw)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_WINDOW)
endif ()

if (PATHFINDER_RUNTIME_SHADER_COMPLICATION)
    add_subdirectory("third_party/spirv-cross")
    add_subdirectory("third_party/glslang")
    target_link_libraries(pathfinder PUBLIC spirv-cross-core spirv-cross-glsl spirv-cross-msl spirv-cross-util glslang glslang-default-resource-limits)
    target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_GLSLANG)
endif ()

if (PATHFINDER_BUILD_DEMO)
    message(STATUS "[Pathfinder] Build demo")

    # Demo common library.
    add_subdirectory(demo/common)

    if ((WIN32 OR LINUX OR APPLE) AND NOT (EMSCRIPTEN OR ANDROID))
        add_subdirectory(demo/native)
    elseif (EMSCRIPTEN)
        # Set output directory to the web demo, so we don't have to copy output files manually.
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/demo/web")

        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -s USE_GLFW=3 -s USE_WEBGL2=1 -s FULL_ES3=1")

        # For debugging. Enable this to obtain detailed call stack.
        # Note: this will affect performance.
        #        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -gsource-map -s ASSERTIONS=2 -s SAFE_HEAP=1 -s STACK_OVERFLOW_CHECK=1 -s NO_DISABLE_EXCEPTION_CATCHING --source-map-base http://127.0.0.1:8000/")

        add_subdirectory(demo/web)
    endif ()
endif ()

if (PATHFINDER_BUILD_SHADER_GENERATOR)
    add_subdirectory("third_party/spirv-cross")
    add_subdirectory("third_party/glslang")

    add_subdirectory(shader_generator)
endif ()

if (PATHFINDER_FEATURE_CUDA)
    if (PATHFINDER_BACKEND_VULKAN)
        message(STATUS "[Pathfinder] Support CUDA interoperability")
        add_subdirectory(pathfinder/gpu/cuda)
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_CUDA)
    else ()
        message(WARNING "[Pathfinder] CUDA interoperability requires PATHFINDER_BACKEND_VULKAN=ON")
    endif ()
endif ()

if (PATHFINDER_FEATURE_AHB)
    if (ANDROID)
        message(STATUS "[Pathfinder] Support AHardwareBuffer interoperability")
        target_compile_definitions(pathfinder PUBLIC PATHFINDER_USE_AHB)
        target_link_libraries(pathfinder PUBLIC android)
        if (PATHFINDER_BACKEND_OPENGL)
            target_compile_definitions(pathfinder PUBLIC GL_GLEXT_PROTOTYPES EGL_EGLEXT_PROTOTYPES)
            target_link_libraries(pathfinder PUBLIC EGL)
        endif ()
    else ()
        message(WARNING "[Pathfinder] AHardwareBuffer interoperability is only supported on Android")
    endif ()
endif ()
