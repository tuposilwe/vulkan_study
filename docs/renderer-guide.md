# Vulkan Renderer Helper Guide

This document is a visual map of the renderer in src/renderer/VulkanApp.cpp. Read it alongside the README.md at the project root.

## 1. Whole application flow

~~~mermaid
flowchart TD
    A[Start main] --> B[Create GLFW window]
    B --> C[Create Vulkan instance]
    C --> D[Create window surface]
    D --> E[Select physical GPU]
    E --> F[Create logical device]
    F --> G[Create swapchain]
    G --> H[Create image views]
    H --> I[Create command pool]
    I --> J[Create shaders and pipeline]
    J --> K[Create semaphores]
    K --> L[Main loop]
    L --> M[Poll GLFW events]
    M --> N[Draw one frame]
    N --> L
    L --> O[Wait for device]
    O --> P[Destroy resources]
~~~

### Why this order?

Vulkan objects have dependencies. A pipeline needs a device. A swapchain needs a surface and device. Image views need swapchain images. Command buffers need a command pool. The order prevents an object from referring to something that does not exist yet.

## 2. Ownership map

~~~mermaid
flowchart LR
    GLFW[GLFW] -->|creates window and surface| Surface[vk::SurfaceKHR]
    Bootstrap[vk-bootstrap] -->|creates and manages| Instance[Instance]
    Bootstrap --> Device[Logical device]
    Bootstrap --> Swapchain[Swapchain]
    App[Application] -->|creates and destroys| Views[Image views]
    App -->|creates and destroys| Pool[Command pool]
    App -->|creates and destroys| Pipeline[Pipeline]
    App -->|creates and destroys| Sync[Semaphores]
~~~

The project uses regular Vulkan-Hpp handles, not vk::raii. Regular handles do not automatically destroy Vulkan objects. Cleanup is explicit.

vk-bootstrap creates the instance and logical device. The renderer wraps those raw handles in non-owning Vulkan-Hpp handles and must not destroy them twice.

## 3. One frame: CPU and GPU sequence

~~~mermaid
sequenceDiagram
    participant CPU
    participant Device as Vulkan device
    participant Present as Presentation engine
    CPU->>Device: Wait for frame timeline value
    CPU->>Present: Acquire next swapchain image
    Present-->>CPU: imageIndex plus imageAvailable semaphore
    CPU->>Device: Wait for image timeline value if needed
    CPU->>CPU: Record command buffer for imageIndex
    CPU->>Device: Submit with Queue::submit2
    Device->>Device: Wait for imageAvailable semaphore
    Device->>Device: Draw triangle
    Device-->>Present: Signal renderFinished[imageIndex]
    Device-->>Device: Signal timeline value
    CPU->>Present: Present and wait for renderFinished[imageIndex]
~~~

### Why two kinds of semaphores?

Timeline semaphores are ideal for tracking increasing GPU progress:

~~~text
submission 1 -> value 1
submission 2 -> value 2
submission 3 -> value 3
~~~

Swapchain acquire and presentation use binary semaphores. The acquire operation signals imageAvailable, and presentation waits for renderFinished.

There is one renderFinished semaphore per swapchain image. Presentation may still be using a semaphore after another image is acquired, so reusing only two semaphores by frame slot is unsafe.

## 4. Dynamic Rendering flow

~~~mermaid
flowchart TD
    A[Command buffer begins] --> B[Barrier: Undefined to ColorAttachmentOptimal]
    B --> C[Begin dynamic rendering]
    C --> D[Attach current swapchain image view]
    D --> E[Bind graphics pipeline]
    E --> F[Set viewport and scissor]
    F --> G[Draw 3 vertices]
    G --> H[End dynamic rendering]
    H --> I[Barrier: ColorAttachmentOptimal to PresentSrcKHR]
    I --> J[Command buffer ends]
~~~

### Why no render pass?

Dynamic Rendering describes active attachments directly with vk::RenderingInfo. This removes the need to create a render pass and framebuffer. The pipeline still knows the target format through vk::PipelineRenderingCreateInfo.

## 5. Image layout transitions

~~~mermaid
stateDiagram-v2
    [*] --> Undefined
    Undefined --> ColorAttachmentOptimal: First Synchronization 2 barrier
    ColorAttachmentOptimal --> PresentSrcKHR: After drawing barrier
    PresentSrcKHR --> Undefined: Next recording may discard old contents
~~~

The first barrier prepares the image for color writes. The second barrier makes the image ready for the presentation engine.

Each transition uses vk::ImageMemoryBarrier2, vk::DependencyInfo, and vk::CommandBuffer::pipelineBarrier2().

## 6. Synchronization responsibilities

| Object | Signaled by | Waited by | Purpose |
|---|---|---|---|
| imageAvailable[frame] | Swapchain acquire | Graphics submission | Do not draw before an image is acquired |
| renderFinished[image] | Graphics submission | Presentation | Do not present before drawing finishes |
| timelineSemaphore | Graphics submission | CPU and device waits | Track increasing GPU completion values |

The timeline semaphore does not replace binary acquire/present semaphores. It tracks application work; binary semaphores connect that work to window-system presentation.

## 7. Triangle data flow

~~~mermaid
flowchart LR
    Draw[draw 3 vertices] --> Vertex[Vertex shader]
    Vertex --> Index[gl_VertexIndex]
    Index --> Position[Triangle position]
    Index --> Color[Vertex color]
    Position --> Rasterizer[Rasterizer]
    Color --> Interpolation[Fragment interpolation]
    Interpolation --> Fragment[Fragment shader]
    Fragment --> Image[Swapchain color image]
~~~

There is no vertex buffer. The vertex shader contains the three positions and colors and selects them using gl_VertexIndex.

## 8. Cleanup dependency graph

~~~mermaid
flowchart TD
    A[Wait for device idle] --> B[Destroy semaphores]
    B --> C[Destroy graphics pipeline]
    C --> D[Destroy pipeline layout]
    D --> E[Destroy command pool]
    E --> F[Destroy image views]
    F --> G[Destroy swapchain]
    G --> H[Destroy logical device]
    H --> I[Destroy surface]
    I --> J[Destroy instance and debug messenger]
    J --> K[Destroy GLFW window]
    K --> L[Terminate GLFW]
~~~

### Why wait first?

The GPU may still be using command buffers, images, pipelines, and semaphores. device.waitIdle() ensures no GPU operation still refers to those objects before destruction.

## 9. Debugging checklist

When validation reports an error, identify which part of the frame sequence is wrong:

1. Is the Vulkan feature enabled when the device is created?
2. Is the object still alive when the GPU uses it?
3. Is the swapchain image in the correct layout?
4. Is the acquire semaphore waited on before drawing?
5. Is the presentation semaphore unique enough for the image still in use?
6. Is the timeline value waited on before reusing a frame slot or image?
7. Is the command buffer reset only after its previous submission completed?

Validation messages usually describe one missing dependency in this graph.
