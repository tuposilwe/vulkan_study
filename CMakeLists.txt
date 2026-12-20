cmake_minimum_required(VERSION 3.20)
project(VulkanEngine LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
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

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
add_executable(VulkanEngine
    ${SOURCE_DIR}/main.cpp
    ${SOURCE_DIR}/renderer/VulkanApp.hpp
    ${SOURCE_DIR}/renderer/VulkanApp.cpp
    ${SOURCE_DIR}/renderer/ThirdPartyImpl.cpp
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
)

# ---------------------------------------------------------------------------
# Shaders: every file listed here is compiled to <name>.spv in the build tree.
# ---------------------------------------------------------------------------
set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SHADER_SOURCES
    "${SHADER_SRC_DIR}/triangle.vert"
    "${SHADER_SRC_DIR}/triangle.frag"
)

set(SHADER_BINARIES)
foreach(shader ${SHADER_SOURCES})
    get_filename_component(shader_name "${shader}" NAME)
    set(spirv "${SHADER_OUTPUT_DIR}/${shader_name}.spv")
    add_custom_command(
        OUTPUT "${spirv}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}"
        COMMAND ${GLSLC_EXECUTABLE} "${shader}" -o "${spirv}"
        DEPENDS "${shader}"
        COMMENT "Compiling shader ${shader_name}"
    )
    list(APPEND SHADER_BINARIES "${spirv}")
endforeach()

add_custom_target(VulkanShaders DEPENDS ${SHADER_BINARIES})
add_dependencies(VulkanEngine VulkanShaders)

target_compile_definitions(VulkanEngine PRIVATE
    SHADER_DIR="${SHADER_OUTPUT_DIR}"
    TEXTURE_PATH="${ASSET_DIR}/textures/krita.jfif"
)
