# Vulkan Engine Study

A small C++20 project for learning Vulkan initialization on Windows. The current program opens a GLFW window, uses vk-bootstrap to initialize Vulkan and enable validation, chooses a graphics GPU, and creates a swapchain for the window.

> The program does not draw or present frames yet. It creates the swapchain and stores its images; rendering commands, image acquisition, and presentation are later steps.

## How startup works

The initialization order is important because later Vulkan objects depend on earlier ones:

```text
GLFW window
  -> Vulkan instance and validation
  -> window surface
  -> physical GPU and queue family
  -> logical device and queue
  -> swapchain and swapchain images
```

### GLFW window

`initWindow()` initializes GLFW and creates a 1280 by 720 window. `GLFW_NO_API` tells GLFW not to create an OpenGL context: Vulkan will render through its own API. The window is also the native target for the Vulkan surface and swapchain.

The main loop currently calls `glfwPollEvents()` until the window is closed. This keeps the window responsive; it does not submit any graphics work.

### Vulkan instance

vk-bootstrap's `InstanceBuilder` creates the application's connection to the Vulkan loader. It supplies the application and engine names, requests Vulkan 1.0, enables validation, and installs the default debug messenger.

GLFW provides the platform-specific instance extensions needed to connect Vulkan to the window system. The program adds `VK_EXT_debug_utils` so validation messages can be routed to its callback.

### Validation layer and debug messenger

The program requires `VK_LAYER_KHRONOS_validation`. `checkValidationLayerSupport()` checks that the layer is installed before instance creation. The layer checks Vulkan calls against the API's rules and reports likely mistakes.

`makeDebugMessengerInfo()` subscribes to warning and error messages. `debugCallback()` prints each message to standard error. The same callback information is attached to instance creation so it can also report issues that happen while the instance is being created. The messenger itself is created after the instance and destroyed before the instance.

If startup says the validation layer is missing, install or enable the Vulkan SDK validation layers for your system.

### Window surface

`createSurface()` uses `glfwCreateWindowSurface()` to connect the Vulkan instance to the GLFW window. A surface represents the window target Vulkan can present images to. The surface is needed to ask which GPUs and display settings can support a swapchain for this particular window.

### Physical GPU and queue family

A physical device (`VkPhysicalDevice`) describes an installed GPU and its supported features. `selectPhysicalDevice()` enumerates the available devices and chooses one that:

- exposes the `VK_KHR_swapchain` device extension;
- has a queue family with at least one graphics queue that can also present to this window;
- reports at least one supported surface format and present mode.

A queue family is a group of queues with similar capabilities. This starter project uses one family for both graphics and presentation to keep device setup simple. The selected GPU name and Vulkan version are printed at startup.

### Logical device and graphics queue

`createLogicalDevice()` creates the application's usable interface to the selected physical GPU. It requests one queue from the chosen family, leaves optional GPU features disabled, and enables `VK_KHR_swapchain` so the application can create and use a swapchain.

`vkGetDeviceQueue()` retrieves the requested queue. Later rendering code will use it to submit command buffers. The queue is retrieved now, but no commands are submitted yet.

### Swapchain support and choices

`querySwapchainSupport()` asks the selected GPU for the surface capabilities, supported image formats, and presentation modes. These values can vary by GPU, window system, and window, so the program queries them rather than assuming fixed settings.

The selection helpers make these choices:

- **Image format:** `chooseSurfaceFormat()` prefers `B8G8R8A8_SRGB` with the nonlinear sRGB color space, then falls back to the first supported format. This describes the color layout and color space of each swapchain image.
- **Presentation mode:** `choosePresentMode()` prefers mailbox mode when available. It can reduce latency by replacing an older queued image. FIFO is the fallback and is guaranteed by Vulkan; it queues images for display refresh.
- **Image extent:** `chooseSwapchainExtent()` uses the surface's fixed extent when supplied. Otherwise it takes the window's framebuffer size and clamps it to the surface's supported minimum and maximum. The extent is in pixels, which matters on high-DPI displays.
- **Image count:** `createSwapchain()` requests one more image than the surface minimum, limited by the maximum when one is specified. More than one image lets the application work on an image while another is displayed.
- **Composite alpha:** Opaque is preferred, with other supported modes used as fallbacks. This controls how the window system composites the swapchain with content behind the window.

### Swapchain creation

`createSwapchain()` first checks that the surface supports color-attachment images, since that is the intended use for these images. It fills in `VkSwapchainCreateInfoKHR` with the surface, selected format, color space, extent, image count, image usage, transform, alpha mode, and presentation mode, then calls `vkCreateSwapchainKHR()`.

The images belong to the swapchain, so the application does not create or destroy them directly. `vkGetSwapchainImagesKHR()` retrieves their handles. The program stores the handles, selected format, and extent for later rendering setup, such as creating image views and framebuffers.

### Cleanup

On normal shutdown, `cleanup()` releases dependent objects before the objects they depend on: swapchain, logical device, debug messenger, surface, Vulkan instance, then GLFW window and GLFW itself. The swapchain must be destroyed before its device, and the surface before its instance.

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

The program prints the selected GPU and Vulkan version, then creates a window and swapchain. Close the window to exit.

## Project files

- `src/main.cpp` — window creation, Vulkan setup, GPU selection, swapchain creation, event loop, and cleanup.
- `shaders/triangle.vert` and `shaders/triangle.frag` — example shader sources. The current program does not compile or load them yet.
- `CMakeLists.txt` — compiler standard, dependency discovery, executable target, and link libraries.

vk-bootstrap and Vulkan-Hpp are fetched at configure time with CMake `FetchContent`. vk-bootstrap handles startup and selection, while Vulkan-Hpp supplies type-safe C++ Vulkan enums and structures used by the application.
