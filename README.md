## Introduction

`vkgdemo` is a homage to the original GDemo created for the Genesis3D engine. This project aims to explore and modernize the concepts from the classic demo using:

* Vulkan: A modern, low-level graphics API for high-performance rendering.
* Modern C++: Advanced C++ features, including modules, to improve code structure and maintainability.

The purpose of this project is twofold:

* To honor the legacy of Genesis3D by reimagining GDemo with cutting-edge rendering technologies.
* To serve as a learning and experimentation platform for Vulkan and modern C++ techniques.

## Why `vkgdemo`?

This project is a blend of nostalgia and innovation. It revisits the legacy of Genesis3D while providing an opportunity to explore Vulkan's capabilities and leverage cutting-edge C++ features for real-time graphics programming.

## Requirements

The code uses C++23 and modules. This is by design, the whole raison d'etre of this project is to push both the build system and compilers to their current limits.

The following versions are required to compile the code:

* CMake 4.0.3 to 4.2, or 4.5 and later. CMake 4.3 and 4.4 expect another value of
  `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD` than the one in `CMakeLists.txt`.
* Ninja, because CMake's Makefile generator doesn't support modules
* GCC 16.2, or Clang 21.1 and later with libstdc++ from GCC 16.2.
* Vulkan 1.4.327, and a GPU driver that supports Vulkan 1.3 and descriptor indexing
* SDL3
* Jolt Physics 5.7

Other dependencies:
* glslc
* spdlog
* Boost libraries
* glm 1.0.1 or later, for its C++ module

Jolt's default options turn on link-time optimization, so build it with the same compiler as the demo,
or with `-DINTERPROCEDURAL_OPTIMIZATION=OFF`. They also turn on AVX2, which the demo then needs, too.

CMake downloads Vulkan Memory Allocator and Dear ImGui.

See [Building the demo](#building-the-demo).

## Building the demo

This describes the build process using cmake. As pre-requisites, you'll
need the above and git installed.

```bash
# Check out the demo.
$ git clone https://github.com/justinasvd/vkdemo.git
# Go to the demo's root directory
$ cd vkdemo
# Configure the build in the build directory.
$ cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
# Build the demo.
$ cmake --build build
```

To build with Clang, add `-DCMAKE_CXX_COMPILER=clang++` to the first `cmake` command.

## Running the demo

```bash
$ ./build/vkgdemo --level assets/squid.bsp
```

`W`, `A`, `S` and `D` fly around, `Space` and left `Ctrl` move up and down, and `Shift` speeds things
up, all relative to the camera. Drag with the left mouse button to look around, and roll with `Q` and `E`.
The cursor is hidden meanwhile, so the edges of the screen don't get in the way.

`F` switches between flying and walking. On foot, `Space` jumps, `Shift` runs, and the camera stays
upright.

Doors open for whoever comes close, flying or on foot. `R` uses a switch or a lever that is right in
front of the camera, and a hint shows up when there is one. Some doors are too low to walk through:
left `Ctrl` crouches, and standing up waits until there is room for it.

`F1` toggles the settings for walking and for the picture, and the frame rate with the GPU time of each
render stage. `F12` toggles full screen, and `Escape` quits.

## License

The source code of `vkgdemo` is distributed under the [Boost Software License 1.0](LICENSE_1_0.txt).
This doesn't cover the levels in `assets/`, which come from the Genesis3D demo, nor an excerpt from
LLVM in the build scripts. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
