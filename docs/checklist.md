# Vulkan feature checklist

What this project already uses from Vulkan, and what is left to learn. Tick an item when it lands, and add the commit or file next to it.

Suggested order: build the debug UI and GPU timing first. With them in place, every later item is easier to test and measure.

## Done

### Setup and core
- [x] Vulkan 1.3 instance and device through vk-bootstrap ([VulkanContext.cpp](../src/renderer/VulkanContext.cpp))
- [x] Validation layers in Debug builds only, with the `VULKAN_STUDY_VALIDATION` override ([build-notes.md](build-notes.md))
- [x] Debug names and command labels for RenderDoc with `VK_EXT_debug_utils` ([debugging.md](debugging.md))
- [x] Memory allocation through VMA

### Rendering
- [x] Dynamic rendering: no render pass or framebuffer objects
- [x] Swapchain that is recreated when the window is resized
- [x] Alpha blending for transparent sprites ([Pipeline.cpp](../src/renderer/Pipeline.cpp))
- [x] Aspect-correct projection
- [x] Instancing: every quad is drawn with one `drawIndexed` call, with per-instance data in a storage buffer
- [x] 4x MSAA that resolves into the swapchain image, with a transient (lazily allocated) MSAA image

### Synchronization
- [x] Synchronization2 barriers (`pipelineBarrier2`)
- [x] Timeline semaphores for frames in flight and deferred deletion
- [x] Queue family ownership transfer between the transfer and graphics queues

### Descriptors and shaders
- [x] Bindless texture array (descriptor indexing: partially bound, update after bind)
- [x] Immutable samplers (linear and nearest)
- [x] Specialization constants for the texture array size and the sampler count

### Textures and uploads
- [x] Staging buffers and buffer-to-image copies
- [x] Mipmaps generated with `blitImage`
- [x] Dedicated transfer queue for uploads, with a fallback to the graphics queue
- [x] Background decoding thread, so loading does not stall the game
- [x] Unloading a texture frees it once the GPU has stopped using it (tracked by timeline value)

### Text
- [x] Signed distance field font atlas baked with stb_truetype, stored in the bindless array as `R8_UNORM` ([Font.cpp](../src/renderer/Font.cpp))
- [x] A second pipeline for text (`text.frag`): sharp edges at any size with `fwidth`, and outlines
- [x] Both pipelines share compatible layouts, so descriptor sets are bound once; the text draw starts at `firstInstance`
- [x] Per-instance UV rectangle and color tint
- [x] Screen-space (HUD) and world-space text, with left, center and right alignment

## Quick fixes
- [ ] **Pipeline cache.** Save a `VkPipelineCache` to disk so later launches skip compiling the shaders into GPU code. About 30 lines.
- [ ] **Vsync control.** Choose the present mode on purpose: FIFO (vsync) or MAILBOX (low latency), as a setting. vk-bootstrap picks it now, and the game runs uncapped (about 190 fps was measured).

## Biggest learning value
- [ ] **Debug UI.** Dear ImGui with its Vulkan backend and dynamic rendering: frame time, texture count, and toggles for MSAA and filters.
- [ ] **GPU timing.** Use timestamp queries (`vkCmdWriteTimestamp2`) around each pass to measure real GPU milliseconds.
- [ ] **Render to texture and post-processing.** Draw the scene into an offscreen image, then run a second pass over it (bloom, color grading, a CRT effect, screen shake). This is the biggest Vulkan concept the project hasn't touched yet. Teaches:
  - [ ] multiple passes
  - [ ] sampling a render target in a shader
  - [ ] barriers between passes
- [ ] **Compute shaders: a GPU particle system.** Thousands of sparks or bullets at no CPU cost. Teaches:
  - [ ] a compute pipeline
  - [ ] storage buffers written by the GPU
  - [ ] compute-to-graphics barriers
  - [ ] `vkCmdDrawIndirect`, so the GPU decides how many to draw
- [ ] **sRGB and gamma.** Choose sRGB or UNORM formats on purpose for the swapchain and for each texture. A mismatch makes colors too dark or washed out and makes blending look wrong. It matters even more once post-processing arrives.

## Useful later
- [ ] **Push constants.** The fastest way to send small per-draw data. `Pipeline` supports them, but nothing uses them yet. They become useful once there is more than one draw (post-processing, particles, UI).
- [ ] **More pipelines and blend modes.** Sprites and text have their own pipelines now. Next: additive blending (glow, fire) or custom effect shaders for sprites.
- [ ] **Stencil buffer.** Mask sprites: clip UI panels, shaped windows, light only inside an area. The 2D-friendly way to learn depth/stencil attachments.
- [ ] **VRAM budget.** `VK_EXT_memory_budget` through VMA shows how much video memory is used against the limit. A good readout for the debug UI.
- [ ] **Pipeline statistics queries.** Count the vertices and fragments the GPU processed. Pairs with GPU timing: one says how long, the other how much work.
- [ ] **Shaders compiled by the build, with hot reload.** Edit a shader, save, and see the change without restarting. This means recreating pipelines safely while frames are in flight.
- [ ] **More text effects.** Drop shadows and glow: another distance threshold in `text.frag`, sampled at an offset for a shadow.
- [ ] **Multi-channel SDF (MSDF).** Three distance channels keep sharp corners that a single-channel field rounds off.
- [ ] **Device-lost handling.** Recover cleanly, or at least report clearly, when the driver resets.
- [ ] **Compressed textures.** Each pixel takes 4 bytes of VRAM now. BC7 loaded from KTX2 files, with mipmaps made in advance: a quarter of the memory, faster loads, and no blits at runtime.

## Advanced, not needed at this size
- [ ] Buffer device addresses or descriptor buffers: the newest way to manage descriptors
- [ ] Async compute on a separate queue
- [x] Recording command buffers on several threads (`WorkerPool`, one command pool per thread per frame slot). It does not speed up this renderer, which records only two draws, but is ready for scenes with many
- [x] Secondary command buffers, executed inside dynamic rendering (`CommandBufferInheritanceRenderingInfo`, `ContentsSecondaryCommandBuffers`)

## Left out on purpose
- **Depth buffer.** Removed: 2D sprites are drawn back to front with alpha blending, so a depth test adds nothing.

## Needs a newer GPU
The Quadro K620 is a Maxwell card and does not expose these extensions:
- Ray tracing (`VK_KHR_ray_tracing_pipeline`, `VK_KHR_acceleration_structure`)
- Mesh shaders (`VK_EXT_mesh_shader`)
