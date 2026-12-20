# Renderer guide: how the Vulkan side works

This guide covers everything inside `src/renderer/`. Read [architecture.md](architecture.md) first for how the renderer fits with the rest of the project.

The renderer uses Vulkan 1.3 with these features:

| Feature | What it replaces | Why it is used |
|---|---|---|
| Dynamic Rendering | Render pass and framebuffer objects | Far less setup; attachments are described while recording |
| Synchronization 2 | The original barrier and submit functions | Clearer barriers with stage and access in one struct |
| Timeline semaphores | Per-frame fences | One counter tracks all GPU progress |
| Vulkan-Hpp | The C API | C++ types and exceptions instead of raw structs and result codes |
| vk-bootstrap | Hundreds of lines of setup | Picks a GPU, creates the device and the swapchain |
| VMA | Manual memory type selection | Allocates GPU memory for buffers and images |

## 1. Class responsibilities

```mermaid
classDiagram
    class Renderer {
        drawFrame(FrameData)
        preloadTexture(name)
        onResize()
        waitIdle()
    }
    class VulkanContext {
        device()
        allocator()
        graphicsQueue()
        immediateSubmit(record)
    }
    class Swapchain {
        recreate()
        image(i)
        imageView(i)
        depthImageView()
    }
    class Pipeline {
        handle()
        layout()
    }
    class Texture {
        imageView()
        sampler()
    }
    class Buffer {
        write(data, size)
        createDeviceLocal(...)
    }
    Renderer *-- VulkanContext : owns
    Renderer *-- Swapchain : owns
    Renderer *-- Pipeline : owns
    Renderer *-- "many" Texture : caches
    Renderer *-- "many" Buffer : owns
    Swapchain ..> VulkanContext : uses
    Texture ..> VulkanContext : uses
    Buffer ..> VulkanContext : uses
```

| Class | Lifetime | Owns |
|---|---|---|
| `VulkanContext` | Whole program | Instance, surface, physical device, logical device, queue, VMA allocator, upload command pool |
| `Swapchain` | Rebuilt on resize | Swapchain, its image views, depth image and depth view |
| `Pipeline` | Rebuilt if the color format changes | Pipeline layout and graphics pipeline |
| `Texture` | Until shutdown, once loaded | Image, memory, image view, sampler |
| `Buffer` | Until its owner frees it | Buffer and its memory |
| `Renderer` | Whole program | All of the above, plus command buffers, semaphores and descriptors |

## 2. Setting up the device: `VulkanContext`

```mermaid
flowchart TD
    A["vkb::InstanceBuilder<br/>require Vulkan 1.3<br/>validation layers + debug messenger"] --> B["glfwCreateWindowSurface<br/>Vulkan's handle to the window"]
    B --> C["vkb::PhysicalDeviceSelector<br/>a GPU that can present to the surface"]
    C --> D["vkb::DeviceBuilder<br/>enable dynamicRendering,<br/>synchronization2, timelineSemaphore"]
    D --> E["get graphics queue<br/>and its family index"]
    E --> F["vmaCreateAllocator"]
    F --> G["transient command pool<br/>for one-time uploads"]
```

### Why each piece

- **Instance.** The connection between the program and the Vulkan driver. Validation layers are switched on here; they check every call and print mistakes.
- **Surface.** Vulkan does not know what a window is. The surface is the bridge, and GLFW creates the right one for Windows.
- **Physical device.** The actual GPU. vk-bootstrap picks one that can draw and present to the surface.
- **Logical device.** The program's private connection to that GPU. Features must be turned on now; using a feature that was not enabled is an error.
- **Queue.** Where command buffers are submitted. This renderer uses one queue for both drawing and presenting.
- **Allocator.** GPU memory comes in several types with different speeds and CPU access. VMA picks the right type for each request.

### `immediateSubmit`

Some work happens once, such as copying a texture into GPU memory. `immediateSubmit` takes a function that records commands, submits them, and waits for the GPU to finish before returning. It is simple and safe, but it stalls, so it is only used during loading.

## 3. Window-sized resources: `Swapchain`

A swapchain is a small set of images, usually 2 or 3, that take turns being shown on screen. While one is displayed, the program draws into another.

```mermaid
flowchart LR
    subgraph sc["Swapchain"]
        I0["image 0"]
        I1["image 1"]
        I2["image 2"]
    end
    I0 --> V0["view 0"]
    I1 --> V1["view 1"]
    I2 --> V2["view 2"]
    D["depth image<br/>one, same size"] --> DV["depth view"]
```

- **Images** belong to the presentation engine. The program never creates or destroys them individually.
- **Image views** tell the pipeline how to read an image: format, 2D, color aspect. The program creates and destroys these.
- **Depth image.** Stores how far away each pixel's surface is, so closer objects hide farther ones. There is only one, shared by both frames in flight. Each frame's first barrier waits for the previous frame's depth tests to finish before clearing it, which is cheap because the depth image is only needed while drawing. The renderer picks the first format the GPU supports out of D32, D32 with stencil, and D24 with stencil.

`recreate()` builds the new swapchain while passing in the old one, which lets the driver reuse resources, then destroys the old one.

## 4. One frame in detail

```mermaid
sequenceDiagram
    participant CPU as Renderer (CPU)
    participant TL as Timeline semaphore
    participant SC as Swapchain
    participant Q as Graphics queue (GPU)
    participant P as Presentation engine

    CPU->>CPU: resolve each quad's texture descriptor
    CPU->>TL: wait for frameTimelineValues[slot]
    Note over CPU,TL: GPU has finished the last frame that used this slot
    CPU->>SC: acquireNextImageKHR, signal imageAvailable[slot]
    SC-->>CPU: imageIndex
    CPU->>TL: wait for imageTimelineValues[imageIndex] if newer
    CPU->>CPU: write camera matrix to cameraBuffers[slot]
    CPU->>CPU: reset and record commandBuffers[imageIndex]
    CPU->>Q: submit2: wait imageAvailable[slot]
    Note over CPU,Q: signal renderFinished[imageIndex] and timeline value N
    CPU->>CPU: remember N for this slot and this image
    CPU->>P: presentKHR, waits renderFinished[imageIndex]
    CPU->>CPU: slot = (slot + 1) % 2
```

### Two counters: frame slot and image index

These are easy to mix up.

| | Frame slot | Image index |
|---|---|---|
| Chosen by | The renderer, round robin 0, 1, 0, 1 | The swapchain, any order |
| Count | `MAX_FRAMES_IN_FLIGHT` = 2 | Number of swapchain images, often 3 |
| Indexes | `imageAvailable_`, `cameraBuffers_`, `cameraDescriptorSets_`, `frameTimelineValues_` | `commandBuffers_`, `renderFinished_`, `imageTimelineValues_` |
| Why | Limits how far the CPU runs ahead | Some objects must follow the image, not the frame |

### Why the two waits

1. **Wait for the frame slot.** The camera buffer for this slot was read by the GPU two frames ago. Overwriting it before the GPU finished would change an old frame mid-draw.
2. **Wait for the image.** The swapchain can hand back an image whose command buffer is still running from an older frame. Re-recording a running command buffer is an error.

### Why each kind of semaphore

| Semaphore | Signaled by | Waited on by | Purpose |
|---|---|---|---|
| `imageAvailable_[slot]` | Acquire | Queue submit | Do not draw into an image that is still on screen |
| `renderFinished_[image]` | Queue submit | Present | Do not show an image before drawing finishes |
| `timelineSemaphore_` | Queue submit, value goes up by 1 each frame | CPU, with `waitSemaphores` | Know when old GPU work is done |

Binary semaphores are on or off and are required by the swapchain. The timeline semaphore is a counter that only goes up, which makes it easy to ask "has frame 57 finished?"

`renderFinished_` is per image, not per slot, because the presentation engine may hold a semaphore until that same image is acquired again. Reusing it earlier triggers a validation error.

## 5. Recording commands

```mermaid
flowchart TD
    A["begin command buffer"] --> B["barrier: swapchain image<br/>Undefined to ColorAttachmentOptimal"]
    B --> C["barrier: depth image<br/>Undefined to DepthStencilAttachmentOptimal"]
    C --> D["beginRendering<br/>color: clear to background<br/>depth: clear to 1.0"]
    D --> E["bind pipeline<br/>alpha blending on, depth test off"]
    E --> F["bind set 0: camera for this slot"]
    F --> G["set viewport and scissor to window size"]
    G --> H["bind quad index buffer"]
    H --> loop{"next quad?"}
    loop -- yes --> tex{"texture differs<br/>from last quad?"}
    tex -- yes --> bind["bind set 1: its texture"] --> push
    tex -- no --> push["push model matrix<br/>widened by the texture's aspect ratio"]
    push --> draw["drawIndexed 6 indices"] --> loop
    loop -- no --> I["endRendering"]
    I --> J["barrier: swapchain image<br/>ColorAttachmentOptimal to PresentSrc"]
    J --> K["end command buffer"]
```

### Image layouts and barriers

A GPU stores an image differently depending on what it is about to do with it. The layout says which arrangement is in use. A barrier changes the layout and also tells the GPU what must finish before what.

```mermaid
stateDiagram-v2
    [*] --> Undefined: start of each frame
    Undefined --> ColorAttachmentOptimal: barrier before drawing
    ColorAttachmentOptimal --> PresentSrcKHR: barrier after drawing
    PresentSrcKHR --> [*]: shown on screen
```

Starting from `Undefined` tells the GPU the old contents can be thrown away. That is fine because the image is cleared anyway.

Each barrier names:

- **src stage and access.** The earlier work that must finish, such as color attachment writes.
- **dst stage and access.** The later work that must wait, such as presentation.

Two choices in the first barriers are easy to get wrong:

- **The color barrier's source stage is color attachment output, not top of pipe.** The submit waits on `imageAvailable` at the color attachment output stage. Using that same stage as the barrier's source chains the two, so the layout change happens only after the presentation engine has released the image.
- **The depth barrier's source is the previous frame's depth writes.** Both frames in flight share one depth image. Without this, frame N+1 could clear it while frame N's fragments were still being tested.

### Transparency and draw order

The quad pipeline uses standard alpha blending. Each new pixel is mixed with the pixel already in the image:

```text
color = new.rgb * new.a + old.rgb * (1 - new.a)
```

An alpha of 1 covers what is behind, 0 leaves it untouched, and values in between mix the two.

```mermaid
flowchart LR
    bg["clear to background"] --> l0["layer -1 quads"] --> l1["layer 0 quads"] --> l2["layer 1 quads"] --> out["final image"]
```

Blending depends on what is already drawn, so order matters: back to front. The game sorts entities by `layer` before building the FrameData, and the renderer draws quads in exactly that order.

The depth test is turned off for this pipeline. With it on, a fully transparent pixel would still write depth and hide anything drawn behind it later, and quads at the same depth would hide each other in scene order. The depth image still exists, ready for a future 3D pipeline that sets `depthTest = true` in its `PipelineConfig`.

### Why no render pass?

Older Vulkan code creates render pass and framebuffer objects up front. Dynamic Rendering replaces both: `beginRendering` takes the attachments directly. The pipeline still has to know the formats, which it gets from `PipelineRenderingCreateInfo`.

## 6. Shaders, descriptors and push constants

```mermaid
flowchart LR
    subgraph set0["Set 0: per frame"]
        b00["binding 0<br/>uniform buffer<br/>CameraUniform.viewProjection"]
    end
    subgraph set1["Set 1: per texture"]
        b10["binding 0<br/>combined image sampler"]
    end
    subgraph push["Push constants"]
        pc["mat4 model<br/>64 bytes"]
    end
    b00 --> VS["triangle.vert"]
    pc --> VS
    b10 --> FS["triangle.frag"]
    VS -- "fragUV" --> FS
```

The vertex shader has no vertex buffer. It keeps the four corners of a unit quad in an array and picks one with `gl_VertexIndex`. The index buffer `0 1 2 0 2 3` turns four corners into two triangles.

```mermaid
flowchart LR
    idx["index buffer<br/>0,1,2, 0,2,3"] --> vi["gl_VertexIndex"]
    vi --> pos["positions[i]<br/>corner at plus or minus 0.5"]
    vi --> uv["textureCoordinates[i]"]
    pos --> m["push.model *"]
    m --> c["camera.viewProjection *"]
    c --> gl["gl_Position"]
    uv --> frag["fragment shader:<br/>texture(sampler, uv)"]
```

### What each descriptor piece is

- **Descriptor set layout.** The shape of a set: "binding 0 is a uniform buffer for the vertex stage". There are two layouts, one per set.
- **Descriptor pool.** Memory that descriptor sets come from. It is sized for 2 camera sets plus 256 texture sets.
- **Descriptor set.** An actual filled-in set: "binding 0 is this buffer". There are 2 camera sets, one per slot, and one set per loaded texture.
- **Pipeline layout.** Lists the set layouts and the push constant range the pipeline expects.

### Why textures are in their own set

If the camera and texture shared a set, every combination of frame slot and texture would need its own set. With separate sets, set 0 changes once per frame and set 1 changes only when the texture changes. Binding set 1 leaves set 0 in place.

## 7. Memory: `Buffer` and `Texture`

```mermaid
flowchart TD
    subgraph host["Host-visible buffer (hostVisible = true)"]
        h1["VMA_MEMORY_USAGE_AUTO<br/>+ sequential write + mapped"] --> h2["CPU writes with write()"]
        h2 --> h3["used for camera buffers<br/>and staging buffers"]
    end
    subgraph dev["Device-local buffer (hostVisible = false)"]
        d1["VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE"] --> d2["filled by a GPU copy<br/>from a staging buffer"]
        d2 --> d3["used for the index buffer"]
    end
```

- **Host-visible memory** is mapped once at creation and stays mapped, so `write()` is just a `memcpy`.
- **Device-local memory** is the fastest for the GPU but the CPU cannot touch it. `Buffer::createDeviceLocal()` creates a staging buffer, copies with `immediateSubmit`, and frees the staging buffer when it goes out of scope.

`Texture` follows the same staging pattern, with two extra barriers to move the image into transfer layout and then shader-read layout.

## 8. Swapchain recreation

```mermaid
flowchart TD
    trig1["Window reports resize"] --> onResize
    trig2["acquire or present throws OutOfDateKHR"] --> flag["swapchainOutOfDate_ = true"] --> next["next drawFrame"] --> onResize
    onResize["onResize()"] --> w["device.waitIdle"]
    w --> f["free per-image command buffers<br/>and renderFinished semaphores"]
    f --> r["swapchain.recreate()"]
    r --> c["create per-image command buffers<br/>and semaphores for the new count"]
    c --> fmt{"color format changed?"}
    fmt -- yes --> p["rebuild pipeline"]
    fmt -- no --> done["done"]
    p --> done
```

The timeline semaphore and the per-slot resources survive a resize. Their values keep counting up, which is fine because waiting on a value that already passed returns at once.

## 9. Debugging checklist

When the validation layer prints an error, ask which step it belongs to:

1. Was the feature enabled when the device was created in `VulkanContext`?
2. Was the object destroyed while the GPU still used it? Check the waits in `drawFrame` and the destruction order.
3. Is the image in the layout the command expects? Check the barriers in `recordCommandBuffer`.
4. Does the shader's `set` and `binding` match the descriptor set layouts in `createDescriptors`?
5. Does the push constant struct in C++ match the shader's block, size and stage?
6. Was a per-image object indexed by frame slot, or the other way round?
7. Did a resize change the image count without rebuilding the per-image objects?

The [Vulkan specification](https://registry.khronos.org/vulkan/specs/1.3/html/) and the validation message's VUID code, such as `VUID-vkCmdDraw-None-08600`, together usually point straight at the rule that was broken.
