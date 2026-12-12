cmake_minimum_required(VERSION 3.20)
project(VulkanEngine)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(glfw3_DIR "C:/libs/glfw-install/lib/cmake/glfw3")

find_package(Vulkan REQUIRED)
find_package(glfw3 REQUIRED)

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

target_link_libraries(VulkanEngine
    PRIVATE
    Vulkan::Vulkan
    glfw
    vk-bootstrap::vk-bootstrap
)
