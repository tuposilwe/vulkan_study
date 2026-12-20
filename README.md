# Vulkan Engine Study

A small C++20 game framework built on Vulkan 1.3. It opens a GLFW window and draws textured quads and text, using Dynamic Rendering, Synchronization 2, timeline semaphores, Vulkan-Hpp, vk-bootstrap and VMA. Box2D simulates the physics.

The code is split into three layers. Game code describes what to draw, the renderer draws it with Vulkan, and core code talks to the operating system. Only the renderer includes Vulkan headers.

```mermaid
flowchart LR
    Game["game/<br/>rules, entities, camera"] -->|"FrameData"| Renderer["renderer/<br/>all Vulkan code"]
    Renderer --> GPU["GPU"]
    Game -.-> Core["core/<br/>window, input, timer, files"]
    Renderer -.-> Core
```

## Documentation

| Read | To learn |
|---|---|
| [docs/architecture.md](docs/architecture.md) | How every file fits together: startup, main loop, data flow, shutdown, the build, and how to add things |
| [docs/renderer-guide.md](docs/renderer-guide.md) | How the Vulkan side works: device setup, swapchain, frame synchronization, barriers, descriptors, memory |
| [docs/debugging.md](docs/debugging.md) | Capturing and inspecting a frame in RenderDoc, and naming new Vulkan objects |
| [docs/build-notes.md](docs/build-notes.md) | Build commands and how to rebuild GLFW |

## Build requirements

- Windows
- CMake 3.20 or newer
- MinGW GCC/G++ with C++20 support
- Vulkan SDK with loader, headers, GLM, VMA, glslc and validation layers
- Internet access on the first configure, to download vk-bootstrap

GLFW is included prebuilt in third_party/glfw. Box2D is included as source in third_party/box2d and built with the project.

## Configure, build and run

    cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
    cmake --build build-mingw
    .\build-mingw\bin\VulkanEngine.exe

This is a Debug build, with the Vulkan validation layers on. For a Release build without them, see [docs/build-notes.md](docs/build-notes.md).

In VS Code, the default build task runs the build, and the "Run VulkanEngine" task builds and starts it. "Run VulkanEngine (release)" builds and starts the Release version.

Expected startup output resembles:

    GPU: Quadro K620
    Validation layers: on
    Dynamic rendering, Synchronization 2, timeline semaphores and bindless descriptor indexing enabled
    Transfer queue: family 1
    Swapchain: 1280x720
    Texture array: 16384 slots
    MSAA: 4x

The demo is a small game, Gem Rush: push Mario from gem to gem before the clock runs out. The clock starts at 20 seconds, each gem adds 4 (up to 30), and falling out of the world costs 5. Boxes drop faster the more gems you have, often right above Mario, and fade away after 8 seconds; the green pad bounces you up to high gems. Controls: the arrow keys push Mario (Up thrusts against gravity), R starts a new round, F11 toggles full screen, and Escape quits.

## Project layout

    vulkan-study/
    ├── CMakeLists.txt
    ├── src/
    │   ├── main.cpp              entry point: runs Application and reports errors
    │   ├── Application.*         main loop: input, game update, draw
    │   ├── core/                 platform code, no Vulkan
    │   │   ├── Window.*          GLFW window and resize events
    │   │   ├── Input.*           keyboard state with game-friendly key names
    │   │   ├── Timer.hpp         delta time between frames
    │   │   └── FileSystem.*      finds shaders and assets next to the executable
    │   ├── renderer/             all Vulkan code
    │   │   ├── VulkanContext.*   instance, surface, GPU, device, queue, allocator
    │   │   ├── Swapchain.*       swapchain, image views, MSAA image, resize
    │   │   ├── Buffer.*          GPU buffers with automatic cleanup and uploads
    │   │   ├── Texture.*         uploads pixels into a sampled GPU image with mipmaps
    │   │   ├── TextureLoader.*   decodes image files on a background thread
    │   │   ├── Font.*            bakes a TrueType font into an atlas and lays out text
    │   │   ├── Pipeline.*        shader loading and graphics pipeline creation
    │   │   ├── Renderer.*        per-frame acquire, record, submit, present
    │   │   ├── FrameData.hpp     what to draw this frame, as plain data
    │   │   ├── DebugUtils.*      object names and command labels for RenderDoc
    │   │   └── ThirdPartyImpl.cpp  compiles VMA, stb_image and stb_truetype once
    │   └── game/                 game logic, no Vulkan
    │       ├── Game.*            update(dt) and building the FrameData
    │       ├── Physics.*         Box2D world, box bodies, fixed-step simulation
    │       ├── Scene.hpp         entities in the world
    │       ├── Transform.hpp     position, rotation, scale
    │       └── Camera.hpp        2D pan and zoom
    ├── shaders/                  GLSL sources, compiled to SPIR-V by CMake
    ├── assets/textures/          images loaded at runtime
    ├── assets/fonts/             fonts loaded at runtime (Fira Sans, OFL license)
    ├── third_party/              GLFW, Box2D, stb_image and stb_truetype
    └── docs/                     architecture, renderer guide, debugging, build notes

The build puts the executable in bin/ inside the build folder. Compiled shaders go to bin/shaders and assets are copied to bin/assets, so the program runs from any working directory.
