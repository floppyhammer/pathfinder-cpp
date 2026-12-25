# Pathfinder C++

[![CMake](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/cmake.yml/badge.svg)](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/cmake.yml)
[![Android](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/android.yml/badge.svg)](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/android.yml)
[![WASM](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/wasm.yml/badge.svg)](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/wasm.yml)
[![Format](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/format.yml/badge.svg)](https://github.com/floppyhammer/pathfinder-cpp/actions/workflows/format.yml)

[![License](https://img.shields.io/badge/license-MIT%2FApache--2.0-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS%20%7C%20Android%20%7C%20iOS%20%7C%20Web-lightgrey)
![Backend](https://img.shields.io/badge/backend-Vulkan%20%7C%20Metal%20%7C%20OpenGL-red)
[![C++ Standard](https://img.shields.io/badge/C%2B%2B-17-green.svg)](https://en.wikipedia.org/wiki/C%2B%2B17)

A high-performance, GPU-accelerated 2D vector graphics library, ported from the original Rust implementation
of [Pathfinder 3](https://github.com/servo/pathfinder). This version brings the power of massively parallel vector
rasterization to the C++ ecosystem, with native **Vulkan**, **OpenGL**, and **Metal** backends.

## Key Features

* **Massively Parallel Rasterization**: Leverages the GPU to rasterize complex vector scenes at high speeds.
* **Dual Rendering Strategies**:
    * **Hybrid Mode**: CPU-assisted binning with hardware rasterization. Optimized for mobile devices and static path
      caching.
    * **GPU-Driven Mode**: Full compute-shader-based pipeline. Minimizes CPU overhead by moving binning and tiling
      entirely to the GPU.
* **Advanced Effects**: Native support for shadows, blurs, gradients, and complex clipping paths.
* **Cross-Platform**: Designed for Windows, Linux, macOS, Android, and Web (Wasm).

## Supported Backends

| Backend            | Hybrid Mode | GPU-Driven Mode | Notes                                               |
|:-------------------|:-----------:|:---------------:|:----------------------------------------------------|
| **Vulkan**         |      ✅      |        ✅        | Best performance                                    |
| **Metal**          |      ✅      |        ✅        | Not MoltenVK                                        |
| **OpenGL 4.3+**    |      ✅      |        ✅        | Desktop standard                                    |
| **OpenGL ES 3.1+** |      ✅      |       ✅*        | *Limited by Storage Image access on some ES devices |
| **OpenGL ES 3.0**  |      ✅      |        ❌        | Compatibility mode                                  |
| **WebGL2**         |      ✅      |        ❌        | Web target                                          |

## Getting Started

### Prerequisites

* C++17 compatible compiler.
* CMake 3.16+.
* Vulkan SDK (if building with Vulkan support or regenerating shaders).

### Building the Library

```bash
git clone --recursive https://github.com/floppyhammer/pathfinder-cpp.git
cd pathfinder-cpp
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

### CMake Options

| Option | Default | Description |
|:-------|:-------:|:------------|
| `PATHFINDER_BACKEND_OPENGL` | `ON` (`OFF` on Apple) | Enable OpenGL backend |
| `PATHFINDER_BACKEND_VULKAN` | `ON` (`OFF` on Apple/Web) | Enable Vulkan backend |
| `PATHFINDER_BACKEND_METAL` | `OFF` (`ON` on Apple) | Enable Metal backend |
| `PATHFINDER_USE_GLES` | Auto (`ON` on Android/Web/Raspberry Pi) | Use OpenGL ES instead of desktop OpenGL |
| `PATHFINDER_RASPBERRY_PI` | Auto (native Pi detection) | Enable Raspberry Pi driver workarounds |
| `PATHFINDER_ENABLE_COMPUTE` | `ON` (`OFF` on Web) | Enable GPU-driven compute render mode |
| `PATHFINDER_BUILD_DEMO` | `OFF` | Build demo executable |
| `PATHFINDER_WINDOW` | `ON` | Include window builder support (GLFW) |
| `PATHFINDER_BUILD_SHADER_GENERATOR` | `OFF` | Build shader generator (run `python3 download_deps.py` first) |

## Demos

### Windows / Linux / macOS

The native demo uses a common application framework.

1. Initialize submodules: `git submodule update --init --recursive`.
2. Open the project in your favorite IDE (CLion, VS) and run the `demo` target.

### Android

1. Open `demo/android` in Android Studio.
2. Deploy to a device supporting GLES 3.0+.

### Web (Emscripten)

1. Set up the Emscripten environment.
2. Run `./build_wasm.sh`.
3. Run `./demo/web/serve.sh` and visit `http://127.0.0.1:8000`.

## Examples

* `examples/cuda_interoperability`: Linux CUDA + Vulkan interoperability example.
* `examples/ahb_interoperability`: Android `AHardwareBuffer` interoperability example.

## Acknowledgments

This project is a port of the [Pathfinder](https://github.com/servo/pathfinder) engine developed by the Servo project.
