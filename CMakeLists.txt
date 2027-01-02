# SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
# SPDX-License-Identifier: BSL-1.0

cmake_minimum_required(VERSION 4.0 FATAL_ERROR)

# Prevent in-source builds
set(CMAKE_DISABLE_IN_SOURCE_BUILD ON)
set(CMAKE_DISABLE_SOURCE_CHANGES ON)

# Enable `import std`, which has to happen before project(). The value depends on the CMake version,
# see Help/dev/experimental.rst in its sources. Another one is "a9e1cf81-9932-4810-974b-6eccaf14e457".
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "d0edc3af-4c50-42ea-a356-e2862fe7a444")

project(vkgdemo LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

include(sanitizers)
include(FetchContent)

option(ENABLE_DISPATCH_LOADER_DYNAMIC "Enable dynamic loading of Vulkan functions using a dispatch loader" ON)

# Find dependencies
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# Big dependencies have to be installed. Small ones can be fetched.
find_package(Vulkan COMPONENTS glslc REQUIRED)

# The first version with the Vulkan module
message(STATUS "Found Vulkan: ${Vulkan_VERSION}")
if(${Vulkan_VERSION} VERSION_LESS "1.4.327")
  message(FATAL_ERROR "Minimum required Vulkan version for C++ modules is 1.4.327. "
           "Found ${Vulkan_VERSION}."
  )
endif()

# Set up Vulkan C++ module as a library
add_library(vulkan_module)
target_sources(vulkan_module
PUBLIC
  FILE_SET vulkan_modules TYPE CXX_MODULES
  BASE_DIRS ${Vulkan_INCLUDE_DIR}
  FILES
    "${Vulkan_INCLUDE_DIR}/vulkan/vulkan_video.cppm"
    "${Vulkan_INCLUDE_DIR}/vulkan/vulkan.cppm"
)
target_compile_features(vulkan_module PUBLIC cxx_std_23)
set_target_properties(vulkan_module PROPERTIES CXX_MODULE_STD ON)
target_compile_definitions(vulkan_module
PRIVATE
  VULKAN_HPP_CXX_MODULE_EXPERIMENTAL_WARNING
PUBLIC
  $<$<BOOL:${ENABLE_DISPATCH_LOADER_DYNAMIC}>:VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1>
)
target_link_libraries(vulkan_module PUBLIC
  $<IF:$<BOOL:${ENABLE_DISPATCH_LOADER_DYNAMIC}>,Vulkan::Headers,Vulkan::Vulkan>
)

# Set up the glm C++ module as a library
find_package(glm CONFIG REQUIRED)
find_path(GLM_INCLUDE_DIR glm/glm.cppm REQUIRED)
add_library(glm_module)
target_sources(glm_module
PUBLIC
  FILE_SET glm_modules TYPE CXX_MODULES
  BASE_DIRS ${GLM_INCLUDE_DIR}
  FILES
    "${GLM_INCLUDE_DIR}/glm/glm.cppm"
)
target_compile_features(glm_module PUBLIC cxx_std_23)
# Without these, the module exports everything beyond the core in separate namespaces
target_compile_definitions(glm_module PRIVATE
  GLM_EXT_INLINE_NAMESPACE
  GLM_GTC_INLINE_NAMESPACE
)
target_link_libraries(glm_module PUBLIC glm::glm)

find_package(Boost CONFIG COMPONENTS program_options REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SpdLog REQUIRED IMPORTED_TARGET
  spdlog
)

find_package(SDL3 REQUIRED)

find_package(Jolt CONFIG REQUIRED)

# Declare use of dependencies
FetchContent_Declare(vma
  GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
  GIT_TAG e722e57c891a8fbe3cc73ca56c19dd76be242759
  GIT_PROGRESS ON)
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG 1ddd7ee13d12cf2663ca175141e38398fab39711 # v1.93.1
  GIT_PROGRESS ON)
FetchContent_MakeAvailable(vma imgui)

# Dear ImGui has no build system of its own
add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
target_compile_definitions(imgui PRIVATE
  $<$<BOOL:${ENABLE_DISPATCH_LOADER_DYNAMIC}>:VK_NO_PROTOTYPES>
)
target_link_libraries(imgui PUBLIC
  $<IF:$<BOOL:${ENABLE_DISPATCH_LOADER_DYNAMIC}>,Vulkan::Headers,Vulkan::Vulkan>
  SDL3::SDL3
)

# Define sources
set(SOURCE_FILES
  gdemo/application.cppm
  gdemo/bsp/bsp_file.cppm
  gdemo/bsp/entity.cppm
  gdemo/bsp/level.cppm
  gdemo/bsp/level_effects.cppm
  gdemo/bsp/level_lights.cppm
  gdemo/bsp/level_mesh.cppm
  gdemo/bsp/level_solids.cppm
  gdemo/bsp/motion.cppm
  gdemo/camera.cppm
  gdemo/fixed_timestep.cppm
  gdemo/fly_controller.cppm
  gdemo/frame_rate.cppm
  gdemo/gdemo.cppm
  gdemo/level_shaders.cppm
  gdemo/machinery.cppm
  gdemo/mechanism.cppm
  gdemo/noise.cppm
  gdemo/physics.cppm
  gdemo/pose.cppm
  gdemo/scene/bolts.cppm
  gdemo/scene/coronas.cppm
  gdemo/scene/fog_lights.cppm
  gdemo/scene/level_geometry.cppm
  gdemo/scene/level_scene.cppm
  gdemo/scene/level_view.cppm
  gdemo/scene/lighting.cppm
  gdemo/scene/mirrors.cppm
  gdemo/scene/particles.cppm
  gdemo/scene/post_processing.cppm
  gdemo/scene/scene_view.cppm
  gdemo/scene/shadow_maps.cppm
  gdemo/stage_time.cppm
  gdemo/trigger_volume.cppm
  gdemo/vk/api_c_str.cppm
  gdemo/vk/barrier_plan.cppm
  gdemo/vk/debug_ui.cppm
  gdemo/vk/device.cppm
  gdemo/vk/frame_context.cppm
  gdemo/vk/frame_plan.cppm
  gdemo/vk/gpu_image.cppm
  gdemo/vk/gpu_memory_buffer.cppm
  gdemo/vk/instance.cppm
  gdemo/vk/pipeline.cppm
  gdemo/vk/render_graph.cppm
  gdemo/vk/render_graph_recording.cppm
  gdemo/vk/render_graph_setup.cppm
  gdemo/vk/render_stage.cppm
  gdemo/vk/renderer.cppm
  gdemo/vk/shader.cppm
  gdemo/vk/swapchain.cppm
  gdemo/vk/vk_mem_alloc.cppm
  gdemo/vk/window_surface.cppm
  gdemo/vk/window.cppm
  gdemo/walk_controller.cppm
)

# These run at compile time
option(ENABLE_TESTS "Build the tests along with the demo" ON)
if(ENABLE_TESTS)
  list(APPEND SOURCE_FILES
    tests/barrier_plan.cppm
    tests/frame_plan.cppm
    tests/triggers.cppm
  )
endif()

# Compile the shaders. The sources pull the SPIR-V in with #embed.
set(SHADER_FILES
  shaders/bloom_down.frag
  shaders/bloom_up.frag
  shaders/bolt.frag
  shaders/bolt.vert
  shaders/corona.comp
  shaders/corona.frag
  shaders/corona.vert
  shaders/cull_early.comp
  shaders/cull_late.comp
  shaders/debug_ui.frag
  shaders/depth_pyramid.comp
  shaders/fog_light.frag
  shaders/fog_light.vert
  shaders/fullscreen.vert
  shaders/level.frag
  shaders/level.vert
  shaders/mirror.frag
  shaders/particle_sort.comp
  shaders/particles.comp
  shaders/particles.frag
  shaders/particles.vert
  shaders/shadow.vert
  shaders/tonemap.frag
)
set(SHADER_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_BINARY_DIR})
foreach(shader IN LISTS SHADER_FILES)
  cmake_path(GET shader FILENAME shader_name)
  set(spirv ${SHADER_BINARY_DIR}/${shader_name}.spv)
  add_custom_command(
    OUTPUT ${spirv}
    COMMAND Vulkan::glslc --target-env=vulkan1.2 -MD -MF ${spirv}.d -o ${spirv}
            ${CMAKE_CURRENT_SOURCE_DIR}/${shader}
    DEPENDS ${shader}
    DEPFILE ${spirv}.d
    COMMENT "Compiling shader ${shader}"
    VERBATIM
  )
  list(APPEND SPIRV_FILES ${spirv})
endforeach()

# Define build target
add_executable(${PROJECT_NAME})

target_sources(${PROJECT_NAME}
PRIVATE
  FILE_SET vkgdemo_modules TYPE CXX_MODULES FILES
  ${SOURCE_FILES}
PRIVATE
  gdemo/physics.cpp
  src/main.cpp
  ${SPIRV_FILES}
)

# Search path for #embed
target_compile_options(${PROJECT_NAME} PRIVATE --embed-dir=${SHADER_BINARY_DIR})

target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_23)
set_target_properties(${PROJECT_NAME} PROPERTIES CXX_MODULE_STD ON)

target_compile_definitions(${PROJECT_NAME}
PRIVATE
  $<$<BOOL:${ENABLE_DISPATCH_LOADER_DYNAMIC}>:VK_NO_PROTOTYPES>
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  vulkan_module
  glm_module
  Boost::program_options
  SDL3::SDL3
  VulkanMemoryAllocator
  imgui
  Jolt::Jolt
  PkgConfig::SpdLog  
  Threads::Threads
)
