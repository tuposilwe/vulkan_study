# Vulkan Engine Study

A small C++20 project for learning Vulkan initialization on Windows. The current program opens a GLFW window, uses vk-bootstrap to initialize Vulkan with validation, selects a compatible GPU, creates a logical device, and creates a swapchain for the window.

> The program does not draw or present frames yet. It creates the swapchain and retrieves its image handles, but does not acquire images, submit commands, or present frames.

## How startup works

The initialization order is important because later Vulkan objects depend on earlier ones:

```text
GLFW window
  -> Vulkan instance and validation
  -> window surface
  -> physical GPU selection
  -> logical device and queue setup
  -> swapchain and swapchain image retrieval
```

### GLFW window

`initWindow()` initializes GLFW and creates a 1280 by 720 window. `GLFW_NO_API` tells GLFW not to create an OpenGL context: Vulkan will render through its own API. The window is also the native target for the Vulkan surface and swapchain.

The main loop currently calls `glfwPollEvents()` until the window is closed. This keeps the window responsive; it does not submit any graphics work.

### Vulkan instance

vk-bootstrap's `InstanceBuilder` creates the application's connection to the Vulkan loader. It supplies the application and engine names, requests Vulkan 1.0, requests validation layers, and enables vk-bootstrap's default debug messenger. The result is stored in `vkbInstance`.

The program uses vk-bootstrap for instance setup and error reporting rather than implementing local instance-extension and debug-messenger helper functions.

### Validation layer and debug messenger

The program requests `VK_LAYER_KHRONOS_validation` through vk-bootstrap. The validation layer checks Vulkan calls against the API's rules and reports likely mistakes. vk-bootstrap also creates and manages its default debug messenger.

If startup says the validation layer is missing, install or enable the Vulkan SDK validation layers for your system.

### Window surface

`initVulkan()` uses `glfwCreateWindowSurface()` to connect the Vulkan instance to the GLFW window. A surface represents the window target Vulkan can present images to. The surface is needed to ask which GPUs and display settings can support a swapchain for this particular window.

### Physical GPU and queue family

A physical device (`VkPhysicalDevice`) describes an installed GPU and its supported features. `vkb::PhysicalDeviceSelector` receives the window surface and selects a compatible GPU, including the queue and presentation requirements needed by the swapchain. The selected GPU name and Vulkan version are printed at startup.

### Logical device and graphics queue

`vkb::DeviceBuilder` creates the application's usable interface to the selected physical GPU and configures the device queues and required device support. Later rendering code will use a queue to submit command buffers, but no commands are submitted yet.

### Swapchain support and choices

`vkb::SwapchainBuilder` queries the selected GPU and surface for supported swapchain settings and chooses compatible values for the image format, presentation mode, extent, image count, usage, transform, and composite alpha. The exact choices therefore depend on the GPU, window system, and current window state.

### Swapchain creation

`vkb::SwapchainBuilder` creates the swapchain. The images belong to the swapchain, so the application does not create or destroy them directly. `vkbSwapchain.get_images()` retrieves their handles and the program reports their count. The handles are not yet stored in an application-owned container or used to create image views and framebuffers.

### Cleanup

On normal shutdown, `cleanup()` destroys the swapchain before the logical device, destroys the surface before the Vulkan instance, releases the vk-bootstrap instance (including its debug messenger), and then destroys the GLFW window and terminates GLFW.

## Build requirements

- Windows
- CMake 3.20 or newer
- A C++20 compiler (the notes in this repository use MinGW GCC/G++)
- Vulkan SDK, including the Vulkan loader, headers, and `VK_LAYER_KHRONOS_validation`
- GLFW installed at `C:/libs/glfw-install`

`CMakeLists.txt` currently sets `glfw3_DIR` to `C:/libs/glfw-install/lib/cmake/glfw3`. If GLFW is installed elsewhere, update that setting to the directory containing `glfw3Config.cmake`.

### Configure and build

Run these commands from the project directory:

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

If you still need to install GLFW, the project notes use this approach from the GLFW source directory:

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_INSTALL_PREFIX=C:/libs/glfw-install
cmake --build build --target install
```

Make sure the Vulkan SDK is installed and discoverable by CMake before configuring the project.

### Run

```powershell
.\build\VulkanEngine.exe
```

The program prints the selected GPU, Vulkan version, swapchain image count, extent, and format. Close the window to exit.

## Project files

- `src/main.cpp` — window creation, vk-bootstrap Vulkan setup, GPU selection, swapchain creation, event loop, and cleanup.
- `shaders/triangle.vert` and `shaders/triangle.frag` — example shader sources. The current program does not compile or load them yet.
- `CMakeLists.txt` — compiler standard, dependency discovery, executable target, and link libraries.

vk-bootstrap is fetched at configure time with CMake `FetchContent`. Vulkan-Hpp is supplied by the Vulkan SDK and is used for type-safe Vulkan values when reporting the swapchain format and extent.
