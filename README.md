# Vulkan Engine Study

This C++20 project opens a GLFW window and renders a colored triangle with Vulkan 1.3. It uses regular Vulkan-Hpp handles, vk-bootstrap for setup, Dynamic Rendering, Synchronization 2, a timeline semaphore, and binary semaphores for swapchain acquire/presentation.

## Rendering order

The startup order is:

    GLFW window
      -> Vulkan instance and validation
      -> window surface
      -> physical GPU selection
      -> logical device and queues
      -> swapchain and image views
      -> command pool and command buffers
      -> shaders and graphics pipeline
      -> semaphores
      -> acquire, draw, submit, and present

The order matters because every later object depends on earlier objects.

## Window and instance

initWindow() creates a 1280x720 GLFW window with GLFW_NO_API. This prevents GLFW from creating an OpenGL context because Vulkan owns rendering. The window is currently non-resizable, so swapchain recreation is not implemented yet.

vkb::InstanceBuilder creates the Vulkan instance. The application requests Vulkan 1.3 because the renderer uses Dynamic Rendering, Synchronization 2, and timeline semaphores. Validation layers and vk-bootstrap's debug messenger are enabled during development.

## Surface, GPU, and device

GLFW creates the platform-specific VkSurfaceKHR. The surface connects Vulkan to the window and is passed to vkb::PhysicalDeviceSelector so a GPU and queue family that support both graphics and presentation can be selected.

vkb::DeviceBuilder creates the logical device and enables these features through the device pNext chain:

    dynamicRendering  = true
    synchronization2  = true
    timelineSemaphore = true

vk-bootstrap owns instance/device creation. The renderer wraps those handles in non-owning regular Vulkan-Hpp types such as vk::Device and vk::Queue. Regular Hpp handles are C++ types, but they do not automatically destroy their Vulkan objects.

## Swapchain and image views

vkb::SwapchainBuilder chooses a compatible surface format, present mode, extent, image count, and usage flags. Swapchain images are owned by the presentation system. The application stores their handles and creates one vk::ImageView per image. Image views are destroyed by the application; swapchain images are not destroyed individually.

## Shaders and pipeline

CMake compiles shaders/triangle.vert and shaders/triangle.frag with glslc. The vertex shader uses gl_VertexIndex, so there is no vertex buffer. It selects three positions and three colors. The fragment shader interpolates and writes those colors.

The graphics pipeline uses dynamic viewport and scissor state. Its color format is supplied through vk::PipelineRenderingCreateInfo.

## Dynamic Rendering: why there is no render pass

This renderer skips traditional VkRenderPass and framebuffer objects. Each command buffer uses vk::CommandBuffer::beginRendering(), draws the triangle, and calls endRendering().

vk::RenderingAttachmentInfo describes the current swapchain image view, clear color, load operation, and store operation. Dynamic Rendering is useful here because attachment information is provided directly when commands are recorded and no separate render-pass/framebuffer setup is needed.

## Synchronization 2 and image layouts

Before drawing, the swapchain image transitions from:

    VK_IMAGE_LAYOUT_UNDEFINED
        -> VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL

After drawing, it transitions from:

    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
        -> VK_IMAGE_LAYOUT_PRESENT_SRC_KHR

These transitions use vk::ImageMemoryBarrier2, vk::DependencyInfo, and vk::CommandBuffer::pipelineBarrier2(). Each barrier describes source/destination pipeline stages and access masks.

Dependency info is populated with named fields:

    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;

This avoids mistakes caused by long positional Vulkan-Hpp constructors, where a barrier pointer can accidentally be interpreted as pNext.

## Timeline semaphore

The renderer creates one timeline semaphore with initial value zero. Every submitted frame increments its value:

    frame 1 -> signal 1
    frame 2 -> signal 2
    frame 3 -> signal 3

The CPU waits for a frame slot's previous value before reusing that slot. It also stores a timeline value for every swapchain image and waits before re-recording an image's command buffer. This prevents reuse while the GPU may still be using the image or command buffer.

The timeline semaphore is submitted and signaled through vk::SubmitInfo2 and vk::SemaphoreSubmitInfo. It replaces per-frame fences for internal GPU completion tracking.

## Binary semaphores and presentation

Swapchain acquire and presentation use binary semaphores:

- imageAvailable[currentFrame] is signaled by acquireNextImageKHR().
- renderFinished[imageIndex] is signaled after drawing.
- presentKHR() waits for renderFinished[imageIndex].

There is one renderFinished semaphore per swapchain image, not one per frame slot. Presentation may still be using a semaphore after a different image is acquired. Per-image semaphores prevent the validation error about signaling a binary semaphore still in use by the swapchain.

## One frame in detail

drawFrame() performs this sequence:

1. Wait for the current frame slot's timeline value.
2. Acquire a swapchain image.
3. Wait for the previous submission that used that image.
4. Reset and record its command buffer.
5. Submit with vk::Queue::submit2().
6. Wait on the acquire binary semaphore.
7. Signal the image-specific presentation semaphore.
8. Signal the next timeline value.
9. Present the image.
10. Advance to the next frame slot.

## Cleanup and ownership

cleanup() first waits for the device to become idle. It then destroys semaphores, the pipeline, pipeline layout, command pool, image views, and swapchain. Finally it destroys the logical device, surface, Vulkan instance/debug messenger, GLFW window, and GLFW itself.

The order prevents objects from being destroyed while commands or presentation still reference them. vk-bootstrap-created instance/device objects use compatible cleanup paths, while renderer-owned Vulkan-Hpp objects are explicitly destroyed through vk::Device.

## Build requirements

- Windows
- CMake 3.20 or newer
- C++20 compiler, such as MinGW GCC/G++
- Vulkan SDK with loader, headers, glslc, and validation layers
- GLFW installed at C:/libs/glfw-install

CMakeLists.txt sets glfw3_DIR to C:/libs/glfw-install/lib/cmake/glfw3. Change it if GLFW is installed elsewhere.

## Configure, build, and run

    cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
    cmake --build build-mingw
    .\build-mingw\VulkanEngine.exe

Expected startup output resembles:

    GPU: Quadro K620
    Vulkan-Hpp regular handles enabled
    Dynamic rendering and Synchronization 2 enabled
    Swapchain: 1280x720

## Project layout

    vulkan-study/
    ├── CMakeLists.txt            build configuration, dependencies, shader compilation
    ├── src/
    │   ├── main.cpp              entry point: creates VulkanApp and reports errors
    │   └── renderer/
    │       ├── VulkanApp.hpp     renderer class: Vulkan handles and method declarations
    │       ├── VulkanApp.cpp     initialization, pipeline, drawing, presentation, cleanup
    │       └── ThirdPartyImpl.cpp  compiles the VMA and stb_image implementations once
    ├── shaders/
    │   ├── triangle.vert         vertex positions, UVs and rotation uniform
    │   └── triangle.frag         samples the texture
    ├── assets/
    │   └── textures/krita.jfif   texture loaded at startup
    ├── third_party/
    │   ├── glfw/                 prebuilt GLFW headers, library and CMake config
    │   └── stb/stb_image.h       single-header image loader
    └── docs/
        ├── renderer-guide.md     diagrams of the renderer flow
        └── build-notes.md        build commands and GLFW install steps

Build output goes to build/ or build-mingw/, which git ignores. vk-bootstrap is downloaded by CMake at configure time.
