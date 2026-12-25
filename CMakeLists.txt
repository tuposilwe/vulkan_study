cmake_minimum_required(VERSION 3.20)
project(VulkanEngine LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Debug unless asked otherwise. Debug turns on the Vulkan validation layers
# and keeps optimizations off for the debugger. Release (-O3, NDEBUG) turns
# validation off:
#   cmake -S . -B build-mingw-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug or Release" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Project layout
# ---------------------------------------------------------------------------
set(SOURCE_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(SHADER_SRC_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(ASSET_DIR       "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set(THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
# GLM and VMA come from the installed Vulkan SDK.
find_package(Vulkan REQUIRED)

# GLFW is a prebuilt copy vendored in third_party/glfw.
set(glfw3_DIR "${THIRD_PARTY_DIR}/glfw/lib/cmake/glfw3")
find_package(glfw3 REQUIRED)

find_program(GLSLC_EXECUTABLE glslc REQUIRED)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
FetchContent_Declare(
    vk_bootstrap
    GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
    GIT_TAG v1.4.321
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(vk_bootstrap)

# Box2D 3.1.1 (2D rigid-body physics for the game layer) is vendored in
# third_party/box2d: the library's CMakeLists.txt, LICENSE, include/ and src/
# from the v3.1.1 release. As a subproject it builds only the library; its
# samples and tests are skipped. To upgrade, replace those four with the
# same parts of a newer release.
add_subdirectory(${THIRD_PARTY_DIR}/box2d EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
# Dependencies flow one way: game -> renderer -> Vulkan, and everything may
# use core. Game code never includes Vulkan headers.
set(CORE_SOURCES
    ${SOURCE_DIR}/core/FileSystem.cpp
    ${SOURCE_DIR}/core/Input.cpp
    ${SOURCE_DIR}/core/Window.cpp
    ${SOURCE_DIR}/core/WorkerPool.cpp
)
set(RENDERER_SOURCES
    ${SOURCE_DIR}/renderer/Buffer.cpp
    ${SOURCE_DIR}/renderer/DebugUtils.cpp
    ${SOURCE_DIR}/renderer/Font.cpp
    ${SOURCE_DIR}/renderer/Pipeline.cpp
    ${SOURCE_DIR}/renderer/Renderer.cpp
    ${SOURCE_DIR}/renderer/Swapchain.cpp
    ${SOURCE_DIR}/renderer/Texture.cpp
    ${SOURCE_DIR}/renderer/TextureLoader.cpp
    ${SOURCE_DIR}/renderer/ThirdPartyImpl.cpp
    ${SOURCE_DIR}/renderer/VulkanContext.cpp
)
set(GAME_SOURCES
    ${SOURCE_DIR}/game/Game.cpp
    ${SOURCE_DIR}/game/Physics.cpp
    ${SOURCE_DIR}/game/Silhouette.cpp
)

add_executable(VulkanEngine
    ${SOURCE_DIR}/main.cpp
    ${SOURCE_DIR}/Application.cpp
    ${CORE_SOURCES}
    ${RENDERER_SOURCES}
    ${GAME_SOURCES}
)

# Put the executable in bin/ for every configuration. Shaders and assets are
# placed next to it, so the program finds them at runtime wherever it runs.
set(RUNTIME_DIR "${CMAKE_BINARY_DIR}/bin")
set_target_properties(VulkanEngine PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "$<1:${RUNTIME_DIR}>"
)

target_include_directories(VulkanEngine PRIVATE
    ${SOURCE_DIR}
    ${Vulkan_INCLUDE_DIRS}
    ${THIRD_PARTY_DIR}/stb
)

target_link_libraries(VulkanEngine PRIVATE
    Vulkan::Vulkan
    glfw
    vk-bootstrap::vk-bootstrap
    box2d::box2d
)

# Link the MinGW C++ runtime (libstdc++, libgcc, winpthread) into the
# executable. Otherwise it loads those DLLs from whatever folder comes first
# on PATH, and an older copy, such as the one Git for Windows ships, lacks
# newer functions like std::jthread and the program fails to start.
# vulkan-1.dll stays a normal DLL: it is the system's Vulkan loader.
if(MINGW)
    target_link_options(VulkanEngine PRIVATE -static)
endif()

# ---------------------------------------------------------------------------
# Shaders: every file listed here is compiled to bin/shaders/<name>.spv.
# The Vulkan 1.3 target lets shaders use descriptor indexing without
# extra SPIR-V extensions.
# ---------------------------------------------------------------------------
set(SHADER_OUTPUT_DIR "${RUNTIME_DIR}/shaders")
set(SHADER_SOURCES
    "${SHADER_SRC_DIR}/triangle.vert"
    "${SHADER_SRC_DIR}/triangle.frag"
    "${SHADER_SRC_DIR}/text.frag"
)

set(SHADER_BINARIES)
foreach(shader ${SHADER_SOURCES})
    get_filename_component(shader_name "${shader}" NAME)
    set(spirv "${SHADER_OUTPUT_DIR}/${shader_name}.spv")
    add_custom_command(
        OUTPUT "${spirv}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}"
        COMMAND ${GLSLC_EXECUTABLE} --target-env=vulkan1.3 "${shader}" -o "${spirv}"
        DEPENDS "${shader}"
        COMMENT "Compiling shader ${shader_name}"
    )
    list(APPEND SHADER_BINARIES "${spirv}")
endforeach()

add_custom_target(VulkanShaders DEPENDS ${SHADER_BINARIES})
add_dependencies(VulkanEngine VulkanShaders)

# ---------------------------------------------------------------------------
# Assets: copied to bin/assets on every build.
# ---------------------------------------------------------------------------
add_custom_target(VulkanAssets
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${ASSET_DIR}" "${RUNTIME_DIR}/assets"
    COMMENT "Copying assets"
)
add_dependencies(VulkanEngine VulkanAssets)
