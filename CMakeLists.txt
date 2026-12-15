cmake_minimum_required(VERSION 3.20)
project(VulkanEngine)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(glfw3_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw/lib/cmake/glfw3")

find_package(Vulkan REQUIRED)
find_package(glfw3 REQUIRED)

find_program(GLSLC_EXECUTABLE glslc REQUIRED)

FetchContent_Declare(
    vk_bootstrap
    GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
    GIT_TAG v1.4.321
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(vk_bootstrap)

add_executable(VulkanEngine
    src/main.cpp
)

target_include_directories(VulkanEngine PRIVATE
    # GLM and VMA are provided by the installed Vulkan SDK.
    ${Vulkan_INCLUDE_DIRS}
    # Third-party single-header libraries live in this project directory.
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)

set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SHADER_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/triangle.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/triangle.frag"
)
set(SHADER_BINARIES
    "${SHADER_OUTPUT_DIR}/triangle.vert.spv"
    "${SHADER_OUTPUT_DIR}/triangle.frag.spv"
)

add_custom_command(
    OUTPUT ${SHADER_BINARIES}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}"
    COMMAND ${GLSLC_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/triangle.vert"
            -o "${SHADER_OUTPUT_DIR}/triangle.vert.spv"
    COMMAND ${GLSLC_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/triangle.frag"
            -o "${SHADER_OUTPUT_DIR}/triangle.frag.spv"
    DEPENDS ${SHADER_SOURCES}
    COMMENT "Compiling Vulkan shaders"
)

add_custom_target(VulkanShaders DEPENDS ${SHADER_BINARIES})
add_dependencies(VulkanEngine VulkanShaders)

target_compile_definitions(VulkanEngine
    PRIVATE
    SHADER_DIR="${SHADER_OUTPUT_DIR}"
    TEXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/krita.jfif"
)

target_link_libraries(VulkanEngine
    PRIVATE
    Vulkan::Vulkan
    glfw
    vk-bootstrap::vk-bootstrap
)
