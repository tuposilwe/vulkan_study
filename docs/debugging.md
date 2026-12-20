# Debugging the renderer with RenderDoc

RenderDoc records every Vulkan call of one frame, then lets you step through them: see each draw's inputs and outputs, every texture and buffer, and the full pipeline state. When a sprite is missing, has the wrong texture, or sits in the wrong place, a capture usually shows why within a minute.

This project names its Vulkan objects and labels its command buffers, so a capture reads as "Sprite pipeline" and "Instance buffer, slot 0" instead of "Pipeline 147" and "Buffer 213".

## How names and labels get to RenderDoc

```mermaid
flowchart LR
    Code["Renderer, Swapchain,<br/>VulkanContext, Pipeline"] -->|"DebugUtils::setName<br/>DebugUtils::Label"| Ext["VK_EXT_debug_utils"]
    Ext --> RD["RenderDoc<br/>resource list, event browser"]
    Ext --> VL["Validation layer<br/>error messages"]
```

- src/renderer/DebugUtils.hpp and .cpp wrap the extension:
  - `setName(device, handle, "name")` attaches a name to any Vulkan object.
  - `DebugUtils::Label label(cmd, "name", color)` opens a labeled group of commands and closes it when `label` goes out of scope.
  - `beginLabel` and `endLabel` do the same by hand, for a group that must end at a specific line.
- The extension is enabled because vk-bootstrap turns it on together with the debug messenger (`use_default_debug_messenger()` in VulkanContext.cpp). If you ever turn validation off, the function pointers stay null and every DebugUtils call silently does nothing. The program still runs, but captures show no names.
- Names also improve validation messages. An error then mentions `VkBuffer 0x3000... [Camera buffer, slot 1]` instead of a bare handle.

## What is named

| Object | Name in a capture |
|---|---|
| Device, queue | Main device, Graphics and present queue |
| Swapchain and its images | Swapchain, Swapchain image N, Swapchain image view N |
| Pipeline | Sprite pipeline, Sprite pipeline layout |
| Descriptor layouts and sets | Set 0 layout: camera and instances, Set 1 layout: texture array, Set 0: frame slot N, Set 1: texture array |
| Buffers | Quad index buffer, Camera buffer slot N, Instance buffer slot N (with its capacity) |
| Textures | Texture &lt;file&gt;, Texture view &lt;file&gt;, Sampler &lt;file&gt;, plus the white fallback |
| Sync objects | Frame timeline, Image available slot N, Render finished image N |
| Command buffers | Frame commands image N, Upload commands |

The command labels form this tree in RenderDoc's Event Browser:

    Frame, swapchain image 1
    ├── vkCmdPipelineBarrier2      undefined → color attachment
    ├── vkCmdBeginRendering
    │   └── Sprites: 3 instances
    │       ├── vkCmdBindPipeline, vkCmdBindDescriptorSets, ...
    │       └── vkCmdDrawIndexed(6, 3)
    ├── vkCmdEndRendering
    └── vkCmdPipelineBarrier2      color attachment → present

Texture uploads are labeled "Upload", but they run at startup, so a normal frame capture does not contain them.

## Taking a capture

1. Build the program: `cmake --build build-mingw`.
2. Open RenderDoc (qrenderdoc.exe, installed in C:\Program Files\RenderDoc).
3. Go to the Launch Application tab and set:
   - Executable Path: `<project>\build-mingw\bin\VulkanEngine.exe`
   - Working Directory: `<project>\build-mingw\bin`. Any folder works, because FileSystem finds shaders and assets next to the executable.
4. Click Launch. The window shows a RenderDoc overlay in the top left corner.
5. Press F12 or Print Screen in the game window. The capture appears in RenderDoc's Capture panel. Double-click it to open.

To capture from the command line:

    # PowerShell (the VS Code terminal): & runs a program whose path is in quotes
    & "C:\Program Files\RenderDoc\renderdoccmd.exe" capture -w -c captures\sprite build-mingw\bin\VulkanEngine.exe

    # cmd.exe
    "C:\Program Files\RenderDoc\renderdoccmd.exe" capture -w -c captures\sprite build-mingw\bin\VulkanEngine.exe

Press F12 in the game window, then close it. The capture is saved as captures\sprite_frameN.rdc; open it in qrenderdoc. Keep captures out of git: they hold whole copies of every texture.

## What to look at

| Panel | Use it to |
|---|---|
| Event Browser | Walk the label tree above. Click `vkCmdDrawIndexed` to make it the current event; every other panel then shows the state at that draw. |
| Texture Viewer | See the swapchain image after the draw. On the Inputs tab, see `textures[]`, the whole texture array. Partially bound slots that were never written show as empty. |
| Mesh Viewer | See the vertex shader output (VS Out) for each instance. This project has no vertex buffer: positions come from `gl_VertexIndex` and the instance buffer. |
| Pipeline State | Check what the GPU actually used: blend state (src alpha, one minus src alpha), viewport and scissor, bound descriptor sets, and the value of specialization constant 0 (MAX_TEXTURES, 256). |
| Resource Inspector | Find any object by its name, and see where it is used. |
| Buffer view | Open "Instance buffer, slot N" and set the format to `mat4 model; uint textureIndex; uint pad[3];` to read every instance as a table row. |

To debug a single pixel, right-click it in the Texture Viewer and choose Debug Pixel. RenderDoc steps through the fragment shader for that pixel and shows which texture index it sampled.

## Common problems and where they show

| Symptom | Look at |
|---|---|
| Sprite missing | Mesh Viewer: is the instance off screen? Buffer view: is its model matrix right? Event Browser: is the instance count right? |
| Wrong texture | Buffer view: the instance's `textureIndex`. Texture Viewer, Inputs tab: what is in that array slot. |
| Black or white instead of the image | Texture Viewer: did the upload produce the image? A white quad means the fallback at index 0 was used. |
| Wrong draw order | Instances draw in buffer order. Check the order in the buffer view; it follows each entity's layer. |
| Transparent areas drawn solid | Pipeline State, Output Merger: is blending enabled? |

## Adding names for new code

Name an object right after creating it:

```cpp
myBuffer_ = Buffer(context_.allocator(), size, usage, true);
DebugUtils::setName(context_.device(), myBuffer_.handle(), "Particle buffer");
```

Wrap new GPU work in a label:

```cpp
{
    DebugUtils::Label label(cmd, "Particles", {1.0f, 0.6f, 0.2f, 1.0f});
    // bind, draw ...
} // label closes here
```

A label must open and close in the same command buffer. Close the outer label before `cmd.end()`.
