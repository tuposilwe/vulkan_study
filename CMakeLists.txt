cmake_minimum_required(VERSION 3.20)

project(VulkanEngine)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(glfw3_DIR "C:/libs/glfw-install/lib/cmake/glfw3")

find_package(Vulkan REQUIRED)
find_package(glfw3 REQUIRED)

add_executable(VulkanEngine
    src/main.cpp
)

target_link_libraries(VulkanEngine
    PRIVATE
    Vulkan::Vulkan
    glfw
)