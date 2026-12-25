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
| Bindless descriptor indexing | One descriptor set and one bind per texture | All textures in one array, so every quad draws in a single instanced call, and textures load and unload while frames are in flight |

## 1. Class responsibilities

```mermaid
classDiagram
    class Renderer {
        drawFrame(FrameData)
        preloadTexture(name)
        unloadTexture(name)
        onResize()
        waitIdle()
    }
    class VulkanContext {
        device()
        allocator()
        graphicsQueue()
        immediateSubmit(record)
        maxBindlessTextures()
    }
    class Swapchain {
        recreate()
        image(i)
        imageView(i)
    }
    class Pipeline {
        handle()
        layout()
    }
    class Texture {
        image()
        imageView()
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
| `Swapchain` | Rebuilt on resize | Swapchain and its image views |
| `Pipeline` | Rebuilt if the color format changes | Pipeline layout and graphics pipeline |
| `Texture` | Until shutdown, once loaded | Image, memory, image view, sampler |
| `Buffer` | Until its owner frees it | Buffer and its memory |
| `Renderer` | Whole program | All of the above, plus command buffers, semaphores and descriptors |

## 2. Setting up the device: `VulkanContext`

```mermaid
flowchart TD
    A["vkb::InstanceBuilder<br/>require Vulkan 1.3<br/>Debug builds: validation layers<br/>+ debug messenger"] --> B["glfwCreateWindowSurface<br/>Vulkan's handle to the window"]
    B --> C["vkb::PhysicalDeviceSelector<br/>a GPU that can present to the surface"]
    C --> D["vkb::DeviceBuilder<br/>enable dynamicRendering,<br/>synchronization2, timelineSemaphore,<br/>descriptor indexing"]
    D --> E["get graphics queue<br/>and its family index"]
    E --> F["vmaCreateAllocator"]
    F --> G["transient command pool<br/>for one-time uploads"]
```

### Why each piece

- **Instance.** The connection between the program and the Vulkan driver. Validation layers are switched on here in Debug builds; they check every call and print mistakes. Release builds leave them off, because they add about 20% to every frame (see build-notes.md).
- **Surface.** Vulkan does not know what a window is. The surface is the bridge, and GLFW creates the right one for Windows.
- **Physical device.** The actual GPU. vk-bootstrap picks one that can draw and present to the surface.
- **Logical device.** The program's private connection to that GPU. Features must be turned on now; using a feature that was not enabled is an error.
- **Queue.** Where command buffers are submitted. This renderer uses one queue for both drawing and presenting.
- **Allocator.** GPU memory comes in several types with different speeds and CPU access. VMA picks the right type for each request.

### `immediateSubmit`

Some work happens once at startup, such as filling the quad's index buffer. `immediateSubmit` takes a function that records commands, submits them with a fence, and waits on that fence before returning. It waits only for its own commands, not for frames in flight.

Textures do not use it. Their uploads are recorded into the frame's own command buffer, so loading a texture never makes the CPU wait (section 6, "Loading and unloading during play").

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
    M["MSAA color image<br/>4 samples per pixel,<br/>shared by all frames"] -. "resolved into" .-> sc
```

- **Images** belong to the presentation engine. The program never creates or destroys them individually.
- **Image views** tell the pipeline how to read an image: format, 2D, color aspect. The program creates and destroys these.
- **MSAA color image.** The scene is drawn into this multisampled image instead of the swapchain image directly. It has the swapchain's size and format, so it is rebuilt on resize. See "Anti-aliasing (MSAA)" below.
- **No depth image.** 3D renderers add a depth image that stores how far away each pixel is. This renderer draws 2D sprites back to front instead, so it does not need one. Section 5 explains why.

`recreate()` builds the new swapchain while passing in the old one, which lets the driver reuse resources, then destroys the old one.

### Anti-aliasing (MSAA)

A pixel is either inside a triangle or not, so the edge of a rotated sprite becomes a staircase of whole pixels. Multisample anti-aliasing (MSAA) tests coverage at several points per pixel instead of one:

```mermaid
flowchart LR
    R["rasterizer: test 4 sample<br/>points per pixel"] --> FS["fragment shader runs<br/>once per pixel"]
    FS --> S["its color is stored in<br/>each covered sample"]
    S --> RES["end of rendering: resolve<br/>average the 4 samples"]
    RES --> SC["swapchain image"]
```

An edge pixel whose samples are half inside the sprite resolves to half sprite color and half background, which is what makes the edge look smooth. The fragment shader still runs once per pixel, not once per sample, so the cost is mostly memory and fill rate, not shading.

How the pieces fit together:

- **Sample count.** `Swapchain` picks 4 samples per pixel, or fewer if `framebufferColorSampleCounts` does not allow 4. The startup line prints it as `MSAA: 4x`. The pipeline is built with the same count (`PipelineConfig::samples`); the two must match.
- **The multisampled image.** One `MSAA color image`, with usage color attachment and transient attachment. Its samples are only needed during rendering, so the attachment's `storeOp` is don't care, and VMA prefers lazily allocated memory where the GPU has it (on tile-based mobile GPUs such an image may never get real memory).
- **The resolve.** Dynamic Rendering does it for you: the color attachment points at the MSAA image, with `resolveMode = eAverage` and `resolveImageView` set to the swapchain image. When rendering ends, the GPU averages each pixel's samples into the swapchain image.
- **Sharing between frames.** All frames in flight use the same MSAA image. Its barrier at the start of each frame waits for color-attachment writes from earlier frames, including their resolve, before this frame clears it.

MSAA smooths the edges of geometry, which is what rotated quads need. It does not change pixels inside a sprite; those are already smoothed by the texture filter and mipmaps.

## 4. One frame in detail

```mermaid
sequenceDiagram
    participant CPU as Renderer (CPU)
    participant TL as Timeline semaphore
    participant SC as Swapchain
    participant Q as Graphics queue (GPU)
    participant P as Presentation engine

    CPU->>CPU: build one instance per quad: model matrix and texture index
    CPU->>TL: wait for frameTimelineValues[slot]
    Note over CPU,TL: GPU has finished the last frame that used this slot
    CPU->>SC: acquireNextImageKHR, signal imageAvailable[slot]
    SC-->>CPU: imageIndex
    CPU->>TL: wait for imageTimelineValues[imageIndex] if newer
    CPU->>CPU: write camera matrix and instances into this slot's buffers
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
| Indexes | `imageAvailable_`, `cameraBuffers_`, `instanceBuffers_`, `frameDescriptorSets_`, `frameTimelineValues_` | `commandBuffers_`, `renderFinished_`, `imageTimelineValues_` |
| Why | Limits how far the CPU runs ahead | Some objects must follow the image, not the frame |

### Why the two waits

1. **Wait for the frame slot.** The camera and instance buffers for this slot were read by the GPU two frames ago. Overwriting it before the GPU finished would change an old frame mid-draw.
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
    A["begin command buffer"] --> U["record uploads of textures<br/>loaded since the last frame"]
    U --> B["barrier: swapchain image<br/>Undefined to ColorAttachmentOptimal"]
    B --> M["barrier: MSAA image<br/>Undefined to ColorAttachmentOptimal"]
    M --> D["beginRendering, contents in secondaries<br/>color: MSAA image, clear to background<br/>resolve: swapchain image"]
    D --> X["executeCommands: the secondary command buffers,<br/>recorded on several threads, in draw order"]
    X --> I["endRendering<br/>resolve: average samples<br/>into the swapchain image"]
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

One choice in the first barrier is easy to get wrong: its source stage is color attachment output, not top of pipe. The submit waits on `imageAvailable` at the color attachment output stage. Using that same stage as the barrier's source chains the two, so the layout change happens only after the presentation engine has released the image.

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

Blending depends on what is already drawn, so order matters: back to front. The game sorts entities by `layer` before building the FrameData, and the renderer writes instances in exactly that order. Vulkan guarantees that the instances of one draw call are blended in instance order, so drawing everything in one call keeps the layering correct.

There is no depth test and no depth image. Sorting already puts sprites in the right order, and a depth test would break transparency: a fully transparent pixel would still write depth and hide anything drawn behind it later.

If you add 3D later, you will need depth again. The usual setup is a depth image in `Swapchain`, opaque objects drawn first with depth test and writes on, then transparent objects sorted back to front with the depth test on and writes off.

Each secondary command buffer records the draws themselves:

```mermaid
flowchart TD
    S["begin secondary: inherits the color format and<br/>sample count, RenderPassContinue"] --> F["bind set 0: this slot's camera and instances<br/>bind set 1: the texture array"]
    F --> G["set viewport and scissor to window size"]
    G --> H["bind quad index buffer"]
    H --> E["bind pipeline: sprites or text<br/>alpha blending on"]
    E --> draw["drawIndexed: 6 indices,<br/>one instance per quad of its range"]
    draw --> E
    draw --> Z["end secondary"]
```

### Why no render pass?

Older Vulkan code creates render pass and framebuffer objects up front. Dynamic Rendering replaces both: `beginRendering` takes the attachments directly. The pipeline still has to know the formats, which it gets from `PipelineRenderingCreateInfo`.

### Recording on several threads

Recording commands costs CPU time, and a big scene can spend milliseconds on it. Vulkan lets several threads record at once, as long as no command pool is used by two threads at the same time. The renderer does it like this:

```mermaid
sequenceDiagram
    participant M as Main thread
    participant W as Pool threads
    M->>M: wait for this frame slot (step 2)
    M->>M: reset this slot's recording pools
    M->>W: wake: record jobs 1 and up
    par
        M->>M: record job 0 (sprites)
    and
        W->>W: record job 1 (text), job 2, ...
    end
    W-->>M: all done
    M->>M: record the primary: barriers, beginRendering,<br/>executeCommands(secondaries), endRendering
    M->>M: submit
```

- **Jobs.** `planDrawJobs` splits the frame's draws into at most one job per thread: the sprites in equal chunks of at least `MIN_SPRITES_PER_THREAD` (512) instances, and the text on a thread of its own. A job is a list of instance ranges, each one `drawIndexed` with its `firstInstance`.
- **Threads.** `WorkerPool` (in `core/`) keeps its threads alive between frames, so a frame pays for a wake-up, not a thread start. The calling thread runs job 0 itself rather than sleeping, so a frame with one job wakes nobody. There are as many threads as CPU cores, up to `MAX_RECORDING_THREADS` (4); set the environment variable `VULKAN_STUDY_RECORDING_THREADS` to choose, for example 1 to record everything on the main thread.
- **One pool per thread per frame slot.** Job *i* always runs on thread *i* and records into the secondary command buffer of pool *i*. A pool is reset only after step 2 of `drawFrame` waited for the GPU to finish the frame that last used that slot, and before the threads start, when no thread is using it.
- **Secondary command buffers.** They cannot be submitted alone, only executed from a primary. One that draws inside dynamic rendering must say what it draws into (`CommandBufferInheritanceRenderingInfo`: the color format and sample count of the primary's `beginRendering`) and is begun with `RenderPassContinue`. It inherits no state, so each one binds its own descriptor sets, viewport, scissor, index buffer and pipelines.
- **Order stays fixed.** The primary begins rendering with `ContentsSecondaryCommandBuffers` and executes the secondaries in job order, whichever thread finished first. Sprites still draw before text, and chunks of sprites in instance order, so blending is unchanged. Inside such a rendering only `executeCommands` may be recorded, so the "Draws" debug label goes around the rendering.

**Does it make this renderer faster?** No, and it should not be expected to: instancing already leaves two draws per frame, sprites and text, and recording two draws takes microseconds. Measured on a Release build, 1 recording thread and 4 give the same frame rate, within the variation between two runs. Before the main thread ran job 0 itself, waking a thread and waiting for it cost more than recording the draws. Threads pay off when each one has real work: thousands of separate draws, or many passes such as shadow maps.

## 6. Shaders, descriptors and instancing

```mermaid
flowchart LR
    subgraph set0["Set 0: one per frame slot"]
        b00["binding 0<br/>uniform buffer<br/>camera viewProjection"]
        b01["binding 1<br/>storage buffer<br/>Instance array"]
    end
    subgraph set1["Set 1: only one"]
        b10["binding 0<br/>array of up to 16384 texture2D<br/>partially bound, update after bind"]
        b11["binding 1<br/>2 immutable samplers<br/>linear, nearest"]
    end
    b00 --> VS["triangle.vert"]
    b01 --> VS
    b10 --> FS["triangle.frag"]
    b11 --> FS
    VS -- "fragUV,<br/>flat textureIndex, samplerIndex" --> FS
```

### How instancing works

`drawIndexed(6, instanceCount, ...)` tells the GPU to draw the same 6 indices `instanceCount` times. The vertex shader runs for every vertex of every instance, and `gl_InstanceIndex` says which instance it is in. The shader uses it to read that quad's entry from the instance buffer.

```mermaid
flowchart LR
    draw["drawIndexed(6, N)"] --> i0["instance 0<br/>6 vertices"]
    draw --> i1["instance 1<br/>6 vertices"]
    draw --> iN["instance N-1<br/>6 vertices"]
    i0 --> r0["instances[0]<br/>model, textureIndex, samplerIndex"]
    i1 --> r1["instances[1]"]
    iN --> rN["instances[N-1]"]
```

Each instance entry is 128 bytes: a 64-byte model matrix, a 16-byte UV rectangle (which part of the texture to show), a 16-byte color tint, a 16-byte outline color, a 4-byte texture index, a 4-byte sampler index, a 4-byte outline width, and 4 bytes of padding. Sprites leave the outline fields at zero. The std430 layout used by storage buffers rounds the struct size up to a multiple of its largest alignment, 16 bytes. The C++ struct `InstanceData` has the same padding, and a `static_assert` checks its size.

### How the texture array works ("bindless")

Every loaded texture is written into one slot of a large array. The white fallback is always slot 0. The vertex shader passes the quad's texture index and sampler index to the fragment shader as `flat` values, so they are not blended between corners. The fragment shader pairs an image with a sampler and samples it:

```glsl
texture(sampler2D(textures[nonuniformEXT(textureIndex)],
                  samplers[nonuniformEXT(samplerIndex)]), uv)
```

Four descriptor indexing features make this work. All are core in Vulkan 1.2, and `VulkanContext` checks for them and switches them on:

| Feature | Why it is needed |
|---|---|
| `shaderSampledImageArrayNonUniformIndexing` | Neighbouring pixels in one draw can use different indices. Without it, the index must be the same across a whole draw |
| `descriptorBindingPartiallyBound` | Slots that were never filled are allowed in the array, as long as no quad uses them |
| `descriptorBindingSampledImageUpdateAfterBind` | Slots may be written after the set was bound in a command buffer |
| `descriptorBindingUpdateUnusedWhilePending` | Slots that no running frame reads may be written while frames are still executing on the GPU |

The last two are what make it truly bindless. Without them, a descriptor set may not change while any frame using it is in flight, so adding a texture would mean waiting for the GPU to go idle. To use them, the binding gets the matching flags, its set layout gets `eUpdateAfterBindPool`, and the pool it comes from gets `eUpdateAfterBind`.

### Images and samplers are separate

The array holds `texture2D` entries, which are only pixels. Filtering settings live in a separate `sampler` array of two: linear (smooth, for photos and painted art) and nearest (sharp blocks, for pixel art). Each sprite picks one with `QuadDraw::filter`, which comes from `Entity::filter`.

The samplers are **immutable**: they are passed in the set layout itself (`pImmutableSamplers`), so the set never needs a sampler write. They use clamp to edge, so linear filtering does not pull in pixels from a sprite's opposite edge.

### Loading and unloading during play

```mermaid
sequenceDiagram
    participant Game as Application / game
    participant R as Renderer
    participant GPU

    Game->>R: draw "enemy.png" for the first time
    R->>R: loader thread decodes it;<br/>its quads are skipped meanwhile
    R->>R: take a slot from the free list,<br/>or the next unused one
    R->>R: write the slot (update after bind:<br/>frames in flight keep running)
    R->>GPU: copy on the transfer queue,<br/>mip blits at the start of the next frame
    Note over GPU: frames 41, 42 use the slot
    Game->>R: unloadTexture("enemy.png")
    R->>R: move it to pendingReleases,<br/>tagged with timeline value 42
    Note over R: next frames: read the timeline counter
    GPU-->>R: timeline reaches 42
    R->>R: point the slot at white,<br/>destroy the image,<br/>put the slot on the free list
```

A texture cannot be destroyed the moment it is unloaded, because frames already submitted may still read it. So `unloadTexture` moves it to `pendingReleases_`, tagged with the timeline value of the most recent submitted frame. `releaseFinishedResources()` runs every frame. It reads the timeline counter, which does not wait, and destroys every pending texture whose value has been reached. Its slot is first pointed at the white texture, so a stale index draws white instead of reading a destroyed image. Then the slot goes on `freeTextureIndices_` for the next load.

This is the same timeline semaphore that paces frames. Any GPU resource that must outlive the frames that use it can be released this way.

### One place sets each array size

The fragment shader declares both array sizes as specialization constants:

```glsl
layout(constant_id = 0) const uint MAX_TEXTURES = 1;    // placeholder
layout(constant_id = 1) const uint SAMPLER_COUNT = 1;   // placeholder
layout(set = 1, binding = 0) uniform texture2D textures[MAX_TEXTURES];
layout(set = 1, binding = 1) uniform sampler samplers[SAMPLER_COUNT];
```

At startup the renderer sets `maxTextures_` to the smaller of the GPU's limit (`maxBindlessTextures()`, read from `VkPhysicalDeviceDescriptorIndexingProperties`) and `Renderer::TEXTURE_LIMIT`, 16384. `Renderer::createPipeline` passes `maxTextures_` and `SAMPLER_COUNT` as constants 0 and 1, and the driver compiles the shader with those values. The descriptor set layout uses the same two values, so the shader's arrays and the layout cannot disagree.

```mermaid
flowchart LR
    GPU["GPU limit<br/>maxBindlessTextures()"] --> C["Renderer::maxTextures_"]
    Cap["TEXTURE_LIMIT"] --> C
    C --> L["descriptor set layout<br/>descriptorCount"]
    C --> S["PipelineConfig<br/>specialization constant 0"]
    S --> F["triangle.frag<br/>textures[MAX_TEXTURES]"]
```

### Instance buffer size

Each frame slot's instance buffer starts with room for 1024 quads. If a frame needs more, the buffer for that slot is replaced with one twice as large. That is safe because the frame already waited for the last GPU work that used the slot.

The vertex shader has no vertex buffer. It keeps the four corners of a unit quad in an array and picks one with `gl_VertexIndex`. The index buffer `0 1 2 0 2 3` turns four corners into two triangles.

```mermaid
flowchart LR
    idx["index buffer<br/>0,1,2, 0,2,3"] --> vi["gl_VertexIndex"]
    vi --> pos["positions[i]<br/>corner at plus or minus 0.5"]
    vi --> uv["textureCoordinates[i]"]
    pos --> m["instances[gl_InstanceIndex].model *"]
    m --> c["camera.viewProjection *"]
    c --> gl["gl_Position"]
    uv --> frag["fragment shader:<br/>texture(sampler2D(textures[t], samplers[s]), uv)"]
```

### What each descriptor piece is

- **Descriptor set layout.** The shape of a set: "binding 0 is a uniform buffer for the vertex stage". There are two layouts, one per set. The texture layout also holds the two immutable samplers.
- **Descriptor pool.** Memory that descriptor sets come from. It is sized for 2 frame sets plus 1 texture-array set with `maxTextures_` images and 2 samplers, and created with `eUpdateAfterBind` so the texture set may change while in use.
- **Descriptor set.** An actual filled-in set: "binding 0 is this buffer". There are 2 frame sets, one per slot, and 1 texture-array set.
- **Pipeline layout.** Lists the set layouts the pipeline expects. There are no push constants.

### Why textures are in their own set

Set 0 is per frame slot, because its buffers are rewritten every frame. The texture array is shared by every frame and only changes when a texture loads or is released. Keeping it in a separate set means there is one copy of it instead of one per slot.

## 7. Memory: `Buffer` and `Texture`

```mermaid
flowchart TD
    subgraph host["Host-visible buffer (hostVisible = true)"]
        h1["VMA_MEMORY_USAGE_AUTO<br/>+ sequential write + mapped"] --> h2["CPU writes with write()"]
        h2 --> h3["used for camera, instance<br/>and staging buffers"]
    end
    subgraph dev["Device-local buffer (hostVisible = false)"]
        d1["VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE"] --> d2["filled by a GPU copy<br/>from a staging buffer"]
        d2 --> d3["used for the index buffer"]
    end
```

- **Host-visible memory** is mapped once at creation and stays mapped, so `write()` is just a `memcpy`.
- **Device-local memory** is the fastest for the GPU but the CPU cannot touch it. `Buffer::createDeviceLocal()` creates a staging buffer, copies with `immediateSubmit`, and frees the staging buffer when it goes out of scope.

`Texture` uses the same staging idea, but never waits. Its constructor takes pixels that `TextureLoader` already decoded, fills a staging buffer and creates an image with a full mip chain. The upload is then recorded in two halves, `recordCopy` and `recordMipmaps`. On one queue, `recordUpload` simply records both into the frame's command buffer:

```mermaid
flowchart TD
    A["barrier: all mips<br/>Undefined to TransferDst"] --> B["copyBufferToImage<br/>staging to mip 0"]
    B --> C{"more mips?"}
    C -- yes --> D["barrier: mip i-1<br/>TransferDst to TransferSrc"]
    D --> E["blitImage, linear filter<br/>mip i-1 to mip i, half size"]
    E --> C
    C -- no --> F["barrier: all mips<br/>to ShaderReadOnly,<br/>visible to the fragment shader"]
```

Each blit reads the level the previous step wrote, so a barrier between them turns that write into a readable source. The blits need a format that supports linear blits (`eBlitSrc`, `eBlitDst`, `eSampledImageFilterLinear`); the constructor checks this and falls back to one level if it is missing. Because the format is sRGB, the GPU averages pixels in linear light, which is the correct way to shrink an image.

After submit, the staging buffer moves to `uploadReleases_`, tagged with that frame's timeline value, and `releaseFinishedResources()` frees it once the GPU gets there.

### Uploading on a transfer queue

Many GPUs have a queue family that can only copy (`VK_QUEUE_TRANSFER_BIT` without graphics). It drives separate copy hardware, so uploads there overlap with drawing. `VulkanContext` uses one if it exists; the startup line says `Transfer queue: family N`.

Two things make this harder than one queue:

1. **Blits are graphics work.** A transfer queue can copy but cannot run `vkCmdBlitImage`. So the copy into mip 0 runs on the transfer queue, and the mipmaps are built on the graphics queue.
2. **Queue family ownership.** An image created with exclusive sharing belongs to one queue family at a time. To hand it over, the transfer side records a **release** barrier and the graphics side records a matching **acquire** barrier, with the same families and layouts. A semaphore must order the two submissions.

```mermaid
sequenceDiagram
    participant T as Transfer queue (family 1)
    participant S as transferTimeline_
    participant G as Graphics queue (family 0)

    T->>T: barrier: all mips Undefined to TransferDst
    T->>T: copyBufferToImage: staging to mip 0
    T->>T: release barrier: family 1 to 0
    T->>S: signal value N
    G->>S: wait for value N at the transfer stage
    G->>G: acquire barrier: family 1 to 0
    G->>G: blit mips, barrier to ShaderReadOnly
    G->>G: draw sprites
```

The graphics submit waits on two semaphores: `imageAvailable` at the color-output stage, and the transfer timeline at the transfer stage. So only the mipmap blits wait for the copy; nothing else in the frame does. The transfer command buffer is freed together with the staging buffers, when the frame timeline passes the frame that waited for it.

### Decoding on a background thread

Decoding a large PNG or JPEG can take longer than a frame. `TextureLoader` owns one `std::jthread` that takes requests from a queue, decodes them with stb_image, and puts the pixels in a finished list. The main thread calls `takeFinished()` at the start of each frame, which never waits.

- **Request ids.** Each request carries an id that is stored in the texture's slot. A result whose id no longer matches (the texture was unloaded, or unloaded and requested again) is ignored.
- **Cancelling.** `unloadTexture` removes queued requests for the name, so the thread does not decode images nobody wants. A decode already running finishes and is ignored.
- **One thread.** Requests are decoded in order, so a small texture can wait behind a large one. More threads would load faster but use more memory at once.
- **No Vulkan on the thread.** The loader only produces pixels. All Vulkan calls stay on the main thread, so there is no locking around Vulkan objects.

### Text: SDF fonts and a second pipeline

Text uses the same instance buffer, descriptor sets and vertex shader as sprites, but its own pipeline with its own fragment shader, `text.frag`. Every letter is one instanced quad that shows its rectangle of the font's atlas.

```mermaid
flowchart LR
    ttf["fonts/FiraSans-Regular.ttf"] -->|"Font: stb_truetype renders a<br/>distance field per letter at 48 px"| atlas["atlas, R8_UNORM<br/>one byte per pixel: distance to the outline"]
    atlas -->|"finishLoad, LinearR8"| slot["texture array slot"]
    text["TextDraw 'Score: 10'"] -->|"Font::layout"| glyphs["one rectangle per letter<br/>+ its part of the atlas"]
    glyphs -->|"appendText"| inst["InstanceData per letter:<br/>model, uvRect, color, outline"]
    slot --> inst
```

**Signed distance fields.** A normal font atlas stores how much of each pixel a letter covers. Scaled up, those pixels turn into blur. An SDF atlas stores how far each pixel is from the letter's outline instead: 128 on the outline, more inside, less outside, reaching 0 at 8 pixels away. When the GPU filters between pixels, it blends distances, and blended distances still describe the outline accurately. `text.frag` draws everything above 128 as the letter, so edges stay sharp far above the 48-pixel bake size.

- **Smooth edges at any size.** `fwidth(distance)` says how much the distance changes from one screen pixel to the next. `smoothstep` over that range gives about one pixel of soft edge whether the text is 12 or 300 pixels tall.
- **Outlines for free.** The outline is the same test at a lower threshold: everything above `128 - outlineWidth` is outline, and the letter is drawn over it. `Font::outlineDistance` turns a width in pixels into those units. The field is only 8 pixels wide at the bake size, so outlines are limited to about 15% of the text size.
- **A linear format.** Images use `R8G8B8A8_SRGB`: the GPU converts sRGB colors to linear values when sampling. Distances are not colors, and that conversion would bend them, so the atlas uses `R8_UNORM` (`TextureFormat::LinearR8`). One channel also takes a quarter of the memory.
- **Always linear filtering.** Text ignores `TextureFilter`; nearest filtering would make the distances blocky.
- **`discard` needs a device feature.** Compiled for Vulkan 1.3, `discard` becomes "demote to helper invocation": the pixel writes nothing but keeps running, so its neighbours' `fwidth` stays correct. That needs `shaderDemoteToHelperInvocation`, which `VulkanContext` enables. Without it, validation reports `VUID-VkShaderModuleCreateInfo-pCode-08740` when the text shader loads.
- **Matching interfaces.** Both fragment shaders declare every value the shared vertex shader writes, including the outline that sprites ignore. Otherwise validation warns that the vertex shader's outputs go nowhere.

**Two pipelines in one frame.** `createPipelines` builds the text pipeline from the sprite pipeline's config with only the fragment shader and one specialization constant changed. Recording then goes:

1. Bind the descriptor sets, viewport, scissor and index buffer once. None of them belong to a pipeline, so they survive pipeline switches.
2. Bind the sprite pipeline and draw instances `0` to `spriteCount`.
3. Bind the text pipeline and draw `textCount` instances starting at `firstInstance = spriteCount`. `gl_InstanceIndex` counts from `firstInstance`, so the shader reads the letters' entries.

The descriptor sets stay valid across the switch because the two pipeline layouts are *compatible*: they have the same set layouts and push constant ranges. Vulkan only disturbs bound sets when the layout differs.

- **Draw order.** Text instances come after all sprites, so text is always on top.
- **uvRect.** Each instance carries the offset and size of the part of its texture to show. Sprites use `(0, 0, 1, 1)`, or with `TextureFit::Crop` the middle part of the image that has the quad's proportions; a letter uses its atlas rectangle. Sprite sheets would use the same field.
- **Limits.** Very thin details and sharp corners round off slightly, a property of single-channel distance fields. Letters outside ASCII and Latin-1 draw as `?`.

## 8. Swapchain recreation

```mermaid
flowchart TD
    trig1["Window reports resize"] --> onResize
    trig2["acquire or present throws OutOfDateKHR"] --> flag["swapchainOutOfDate_ = true"] --> next["next drawFrame"] --> onResize
    onResize["onResize()"] --> w["device.waitIdle"]
    w --> f["free per-image command buffers<br/>and renderFinished semaphores"]
    f --> r["swapchain.recreate()<br/>new images, views and MSAA image"]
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
5. Does `InstanceData` in C++ match the shader's `Instance` struct, including padding?
6. Was a per-image object indexed by frame slot, or the other way round?
7. Did a resize change the image count without rebuilding the per-image objects?

The [Vulkan specification](https://registry.khronos.org/vulkan/specs/1.3/html/) and the validation message's VUID code, such as `VUID-vkCmdDraw-None-08600`, together usually point straight at the rule that was broken.
