# Architecture: how the whole project fits together

This guide explains every file in `src/`, how they talk to each other, and why the code is split the way it is. It starts with the big picture and then follows the program from `main()` to a frame on screen and back to shutdown.

For the Vulkan details inside the renderer, such as semaphores, barriers and descriptor sets, read [renderer-guide.md](renderer-guide.md) after this one.

## 1. The three layers

The code is split into three layers plus a small piece of glue.

```mermaid
flowchart TB
    subgraph App["Application (glue)"]
        main["main.cpp"]
        application["Application"]
    end
    subgraph Game["game/ : what the game is"]
        game["Game"]
        scene["Scene and Entity"]
        transform["Transform"]
        camera["Camera"]
    end
    subgraph Renderer["renderer/ : how it is drawn"]
        renderer["Renderer"]
        framedata["FrameData"]
        context["VulkanContext"]
        swapchain["Swapchain"]
        pipeline["Pipeline"]
        texture["Texture"]
        buffer["Buffer"]
    end
    subgraph Core["core/ : talking to the operating system"]
        window["Window"]
        input["Input"]
        timer["Timer"]
        fs["FileSystem"]
    end

    main --> application
    application --> game
    application --> renderer
    application --> window
    application --> input
    game --> framedata
    game --> input
    renderer --> framedata
    renderer --> window
    renderer --> fs
```

| Layer | Folder | Job | Knows about Vulkan? |
|---|---|---|---|
| Core | `src/core/` | Window, keyboard, time, file paths | No |
| Renderer | `src/renderer/` | Everything that touches the GPU | Yes, the only layer that does |
| Game | `src/game/` | Game rules, objects, camera | No |
| Glue | `src/Application.*`, `src/main.cpp` | Creates the layers and runs the loop | Only includes the renderer header |

### Why split it like this?

- **Game code stays simple.** A gameplay programmer writes "move the player left" without thinking about command buffers or memory types.
- **Vulkan code stays in one place.** If something goes wrong on the GPU, you only search `renderer/`.
- **Each part can change alone.** You could swap GLFW for SDL by editing `core/`, or replace the 2D quads with 3D meshes by editing `renderer/`, without rewriting the game.

### The one rule: dependencies point one way

```mermaid
flowchart LR
    G["game/"] -->|"fills"| F["FrameData"]
    F -->|"read by"| R["renderer/"]
    R -->|"calls"| V["Vulkan"]
    G -.->|"uses"| C["core/"]
    R -.->|"uses"| C
```

The game never includes a Vulkan header, and the renderer never includes a game header. They meet at exactly one place: `FrameData`, a plain struct with no Vulkan types in it. That struct is the contract between "what to draw" and "how to draw it".

## 2. File map

| File | What it does | Why it exists |
|---|---|---|
| `main.cpp` | Creates `Application`, runs it, prints any error | Keeps the entry point tiny, so error handling is in one place |
| `Application.*` | Owns window, input, renderer and game, and runs the main loop | Something has to connect the layers; this is the only class that knows all of them |
| `core/Window.*` | Opens the GLFW window and reports resizes | Hides GLFW from everything except core and the surface creation |
| `core/Input.*` | Answers "is this key down?" with game-friendly key names | Game code uses `Key::Left`, not `GLFW_KEY_LEFT` |
| `core/WorkerPool.*` | A few threads that stay alive and run a batch of jobs side by side, the calling thread included | The renderer records command buffers on them; starting threads every frame would cost more than the work |
| `core/Timer.hpp` | Measures seconds between frames | Movement multiplied by delta time runs at the same speed on fast and slow PCs |
| `core/FileSystem.*` | Finds shaders and assets next to the executable, reads binary files | The game must run from any folder, not only from the source tree |
| `renderer/VulkanCommon.hpp` | Includes Vulkan and VMA in the right order | One place to get the include order right |
| `renderer/VulkanContext.*` | Instance, surface, GPU, device, queue, memory allocator | These live for the whole program and almost everything needs them |
| `renderer/Swapchain.*` | Swapchain images, their views, and the multisampled image for anti-aliasing | These depend on window size and are rebuilt together on resize |
| `renderer/Buffer.*` | One GPU buffer plus its memory, freed automatically | Creating a buffer by hand takes 20 lines; this makes it one |
| `renderer/Texture.*` | Turns decoded pixels into a GPU image the shader can sample, with mipmaps | Same reason: hides staging, mipmap generation, layout changes and queue handoff |
| `renderer/TextureLoader.*` | Decodes image files on a background thread | Decoding a large image takes longer than a frame; doing it on the main thread would freeze the game |
| `renderer/Font.*` | Bakes a TrueType font into a signed distance field atlas and lays out text as letter rectangles | All letters of a font share one texture, so all text draws in one instanced call, and SDF letters stay sharp at any size |
| `renderer/Pipeline.*` | Loads shaders and builds the graphics pipeline | Pipeline creation is long and mostly fixed settings |
| `renderer/FrameData.hpp` | Plain list of what to draw this frame | The contract between game and renderer |
| `renderer/Renderer.*` | Runs one frame: wait, acquire, record, submit, present | The heart of the renderer; uses all the classes above |
| `renderer/ThirdPartyImpl.cpp` | Compiles VMA, stb_image and stb_truetype once | Single-header libraries need their code built in exactly one file |
| `game/Transform.hpp` | Position, rotation, scale, and their matrix | Every object needs one |
| `game/Camera.hpp` | 2D pan and zoom | Moves the whole view without moving every object |
| `game/Scene.hpp` | `Entity` and the list of entities | The game world as plain data |
| `game/Game.*` | Updates the scene each frame and builds `FrameData` | Where game rules live |
| `game/Physics.*` | Owns the Box2D world: creates box bodies, steps the simulation in fixed steps, reads bodies back into transforms | Gravity, collisions and stacking without writing a physics engine; kept in the game layer because the renderer never needs it |
| `game/Silhouette.*` | Reads a picture and finds the convex outline of its visible pixels, at most 8 corners | Collision shapes that match what is drawn, so a character with a transparent background touches what it lands on |

## 3. Startup: from `main()` to the first frame

C++ constructs class members in the order they are declared. `Application` declares its members as window, input, renderer, game, so that is the order they are created in.

```mermaid
sequenceDiagram
    participant main
    participant App as Application
    participant Win as Window
    participant Ren as Renderer
    participant Ctx as VulkanContext
    participant Sc as Swapchain
    participant Game

    main->>App: construct
    App->>Win: create 1280x720 GLFW window
    App->>Ren: construct with the window
    Ren->>Ctx: instance, surface, GPU, device, allocator
    Ren->>Sc: swapchain, image views
    Ren->>Ren: command pool, quad index buffer
    Ren->>Ren: descriptor layouts, pool, camera and instance buffers
    Ren->>Ren: 1x1 white fallback texture
    Ren->>Ren: pipeline from compiled shaders
    Ren->>Ren: semaphores, per-image command buffers
    App->>Game: construct, adds the starting entities
    App->>Game: buildFrame
    App->>Ren: preloadTexture for each texture used (decodes now, so the first frame shows everything)
    main->>App: run
```

### Why this order?

Each step needs the one before it:

- The **surface** needs the window, because it is Vulkan's view of that window.
- The **device** needs the surface, because the chosen GPU must be able to present to it.
- The **swapchain** needs the device and surface.
- The **pipeline** needs the swapchain's color format, because it is compiled for that exact format.
- The **game** is created after the renderer only so textures can be preloaded right away.

## 4. The main loop

`Application::run()` repeats the same four steps until the window closes or the game asks to quit.

```mermaid
flowchart TD
    start(["run()"]) --> check{"Window closed or<br/>game wants to quit?"}
    check -- yes --> idle["renderer.waitIdle()"] --> stop(["return to main"])
    check -- no --> poll["window.pollEvents()<br/>handle OS messages, keys, resize"]
    poll --> min{"Window minimized?"}
    min -- yes --> wait["window.waitEvents()<br/>sleep until something happens"] --> check
    min -- no --> resized{"Was it resized?"}
    resized -- yes --> rebuild["renderer.onResize()"] --> tick
    resized -- no --> tick["dt = timer.tick()"]
    tick --> update["game.update(dt, input)<br/>move things, read keys"]
    update --> build["frame = game.buildFrame()<br/>describe what to draw"]
    build --> draw["renderer.drawFrame(frame)"]
    draw --> check
```

### Why each step is there

- **Poll events first.** Without this, Windows thinks the program has frozen, and key states never update.
- **Skip minimized windows.** A minimized window has a size of zero. Vulkan cannot create a zero-sized swapchain, so the loop sleeps until the window is restored.
- **Resize before drawing.** The swapchain images must match the window size, or presentation fails.
- **Delta time.** `dt` is the number of seconds since the last frame. Writing `rotation += speed * dt` gives the same speed at 30 or 300 frames per second. The timer caps `dt` at 0.1 seconds so dragging the window does not make objects jump.
- **Fixed-step physics.** `Game::update` hands `dt` to `Physics::update`, which adds it to an accumulator and runs Box2D in whole steps of 1/60 second. Drawing runs at any rate, but the simulation always advances the same way, so stacks stay stable and results repeat. After stepping, every dynamic body's position and rotation are copied into its entity's transform, and the renderer draws that.
- **Sorted by layer.** `buildFrame` sorts entities by `layer` so transparent sprites are drawn back to front.
- **Update, then build, then draw.** The game changes its state first, then takes a snapshot of it, then the renderer draws that snapshot. The renderer never reads game state directly.

## 5. How data flows from the game to the screen

This is the path one object takes every frame.

```mermaid
flowchart LR
    subgraph game["Game (CPU, no Vulkan)"]
        E["Entity<br/>name, Transform, texture path, layer"]
        T["Transform::matrix()<br/>translate * rotate * scale"]
        Cam["Camera::viewProjection(aspect)<br/>window width / height"]
    end
    subgraph fd["FrameData"]
        Q["QuadDraw<br/>model matrix + texture name"]
        VP["viewProjection matrix"]
    end
    subgraph ren["Renderer (CPU, Vulkan calls)"]
        TC["texture cache<br/>name to texture array index"]
        UBO["camera uniform buffer<br/>one per frame slot"]
        PC["instance buffer, one per frame slot<br/>model matrix + texture index per quad"]
    end
    subgraph gpu["GPU shaders"]
        VS["vertex shader<br/>reads instances[gl_InstanceIndex]<br/>viewProjection * model * corner"]
        FS["fragment shader<br/>textures[index] at UV"]
    end

    E --> T --> Q
    Cam --> VP
    Q -- "texture name" --> TC
    Q -- "model" --> PC
    TC -- "index" --> PC
    VP --> UBO
    UBO --> VS
    PC --> VS
    TC --> FS
    VS --> FS --> Screen[("swapchain image")]
```

### Why nothing looks stretched

Two things could squash a picture, and each is corrected in a different place:

| Problem | Fixed by |
|---|---|
| The window is wider than it is tall, but Vulkan's screen space is -1 to 1 on both axes | `Camera::viewProjection` divides x by the window's aspect ratio, which `Application` reads from the window every frame |
| The quad in the shader is a square, but most images are not | The renderer widens each quad by its texture's width / height before drawing |

So at zoom 1 the screen always shows 2 world units vertically, and the visible width grows or shrinks with the window. A tall, narrow window shows less of the world at the sides.

### Why three different ways to send data to the GPU?

All quads are drawn with **one draw call**. The GPU draws the same unit quad many times, called instancing, and each copy looks up its own data by its instance number.

| Data | How it is sent | Why this way |
|---|---|---|
| Camera matrix | Uniform buffer, set 0 binding 0 | Same for every quad in a frame, so it is written once per frame |
| Model matrix and texture index | Storage buffer, set 0 binding 1, one entry per quad | Different for every quad. A storage buffer can hold thousands of entries, and the shader indexes it with `gl_InstanceIndex` |
| Textures | One array of up to 16384 textures and 2 shared samplers, set 1 | Images must be bound through a descriptor. Putting all of them in one array means nothing is rebound between quads; each quad just carries a texture index and a sampler index |

### Why one draw call matters

Every draw call costs CPU time to record and GPU time to start. With one call per quad, 10,000 bullets would be 10,000 calls. With instancing it is one call no matter how many quads there are, and the per-quad cost is just 128 bytes written to a buffer.

## 6. Inside one frame

`Renderer::drawFrame()` is covered in full detail in the renderer guide. Here is the short version.

```mermaid
flowchart TD
    A["Resolve textures<br/>load any new ones from disk"] --> B["Wait until this frame slot's<br/>previous GPU work finished"]
    B --> C["Acquire a swapchain image"]
    C --> D["Wait if that image is<br/>still in use by older work"]
    D --> E["Write camera matrix and<br/>all instances into this slot's buffers"]
    E --> F["Record commands:<br/>barriers, begin rendering,<br/>one instanced draw, end"]
    F --> G["Submit to the GPU queue"]
    G --> H["Present the image"]
    H --> I["Move to the next frame slot"]
```

### Why "frame slots"?

The CPU prepares frame N+1 while the GPU is still drawing frame N. That overlap is what makes rendering fast. But it means two frames are in flight at once, so anything the CPU writes each frame, like the camera and instance buffers, needs two copies. `MAX_FRAMES_IN_FLIGHT = 2` sets how many copies exist and how far ahead the CPU may run.

## 7. Texture loading

Each texture has a state: **Loading**, **Ready** or **Failed**.

```mermaid
stateDiagram-v2
    [*] --> Loading: first drawn, request sent to the loader thread
    [*] --> Ready: preloadTexture (decodes and waits)
    Loading --> Ready: decoded, put in a free array slot
    Loading --> Failed: file missing or texture limit reached
    Ready --> [*]: unloadTexture (freed once the GPU is done)
    Loading --> [*]: unloadTexture (queued decode cancelled)
    Failed --> [*]: unloadTexture
```

- **Loading:** quads using it are skipped, so they pop in a frame or two later instead of the game freezing.
- **Ready:** drawn normally.
- **Failed:** drawn white, and the file is not retried every frame.

Nothing in loading a texture makes the game wait. The work is split over a thread and two GPU queues:

```mermaid
sequenceDiagram
    participant Main as Main thread
    participant Loader as Loader thread
    participant TQ as Transfer queue
    participant GQ as Graphics queue

    Main->>Loader: request("enemy.png")
    Note over Main: keeps drawing frames
    Loader->>Loader: stb_image decodes the file
    Loader-->>Main: DecodedImage (pixels)
    Main->>Main: staging buffer + image with a full mip chain,<br/>write a free array slot
    Main->>TQ: copy pixels to mip 0, release the image<br/>signals transfer timeline = N
    Main->>GQ: frame: wait for transfer timeline N,<br/>acquire the image, blit the mips, draw
    Note over Main: a few frames later the frame timeline passes this frame:<br/>free the staging buffer and transfer command buffer
```

The copy runs on the transfer queue, which on most GPUs uses separate copy hardware, so it does not take time from drawing. Blits need a graphics queue, so the mipmaps are built at the start of the frame that first draws the texture. A semaphore makes that frame wait for the copy, but only the GPU waits, never the CPU. On a GPU without a transfer queue, the whole upload runs at the start of the frame instead.

### Why mipmaps?

A mipmap chain is a series of copies of the image, each half the size of the previous one, down to 1x1. When a sprite is drawn much smaller than its image, the GPU samples the copy closest to its on-screen size. Without mipmaps it would sample the full image and skip most of its pixels, so fine detail shimmers and flickers as the sprite moves. `Texture::recordMipmaps` builds the chain on the GPU with `vkCmdBlitImage`, each level filtered down from the one above.

### Why a staging buffer?

The fastest GPU memory cannot be written by the CPU at all. So the pixels go into a temporary buffer the CPU can write, and the GPU copies them into fast memory. `Buffer::createDeviceLocal()` does the same thing for the quad's index buffer.

### Why cache textures by name?

Loading an image means reading a file and waiting for the GPU. Doing that every frame would be very slow. The cache means each file is loaded once, no matter how many objects use it.

### Unloading textures

`Renderer::unloadTexture(name)` removes a texture from the cache, for example when leaving a level. The GPU may still be drawing frames that use it, so the image is destroyed a few frames later, when the timeline semaphore shows those frames are done. Its array slot is then reused by the next texture that loads. The renderer guide, section 6, shows the steps.

## 8. Window resize

```mermaid
sequenceDiagram
    participant OS
    participant Win as Window
    participant App as Application
    participant Ren as Renderer
    participant Sc as Swapchain

    OS->>Win: framebuffer size changed
    Win->>Win: resized_ = true
    App->>Win: consumeResized() returns true
    App->>Ren: onResize()
    Ren->>Ren: device.waitIdle()
    Ren->>Ren: free per-image command buffers and semaphores
    Ren->>Sc: recreate()
    Sc->>Sc: new swapchain from the old one
    Sc->>Sc: new image views
    Ren->>Ren: new per-image command buffers and semaphores
    Ren->>Ren: rebuild pipeline only if the color format changed
```

The renderer also notices on its own when Vulkan reports the swapchain is out of date, and runs the same steps at the start of the next frame.

The pipeline is usually kept because the viewport and scissor are "dynamic state": they are set while recording each frame, not baked into the pipeline.

## 9. Shutdown and ownership

Nearly every class cleans up in its destructor. This pattern is called RAII: the object that creates a resource also frees it, automatically, when the object goes away. C++ destroys members in the reverse of their declaration order, so declaration order controls cleanup order.

```mermaid
flowchart TD
    A["run() returns after renderer.waitIdle()"] --> B["~Game: plain data"]
    B --> C["~Renderer body:<br/>wait idle, destroy semaphores,<br/>descriptor pool and layouts, command pool"]
    C --> D["~Pipeline"]
    D --> E["~Texture for each cached texture"]
    E --> F["~Buffer: quad index buffer,<br/>camera and instance buffers"]
    F --> G["~Swapchain: image views,<br/>swapchain"]
    G --> H["~VulkanContext: upload pool,<br/>allocator, device, surface, instance"]
    H --> I["~Input"]
    I --> J["~Window: destroy window,<br/>terminate GLFW"]
```

### Why this order matters

- Everything made from the device must be destroyed before the device. That is why `VulkanContext` is the **first** member of `Renderer`: it is destroyed **last**.
- The Vulkan surface belongs to the window. That is why `Window` is the first member of `Application`: the window outlives the renderer.
- `waitIdle()` runs first so nothing is destroyed while the GPU is still using it.

`Buffer` can be moved but not copied. If two `Buffer` objects pointed at the same GPU buffer, both destructors would free it, which crashes. Moving transfers ownership and empties the source, so exactly one object frees each buffer.

## 10. The build

```mermaid
flowchart LR
    subgraph src["Source tree"]
        cpp["src/**/*.cpp"]
        glsl["shaders/*.vert, *.frag"]
        assets["assets/"]
    end
    subgraph cmake["CMake build"]
        cxx["C++ compiler"]
        glslc["glslc"]
        copy["copy_directory"]
    end
    subgraph bin["build-mingw/bin/"]
        exe["VulkanEngine.exe"]
        spv["shaders/*.spv"]
        out["assets/"]
    end
    cpp --> cxx --> exe
    glsl --> glslc --> spv
    assets --> copy --> out
```

At runtime, `FileSystem` finds the folder containing `VulkanEngine.exe` and loads `shaders/` and `assets/` from beside it. That is why the program works no matter which folder you start it from.

External libraries:

| Library | Where it comes from | Used for |
|---|---|---|
| Vulkan, GLM, VMA | Installed Vulkan SDK | GPU API, math, GPU memory allocation |
| GLFW | `third_party/glfw` (prebuilt for MinGW) | Window and keyboard |
| stb_image | `third_party/stb` | Decoding image files |
| stb_truetype | `third_party/stb` | Rendering font letters into the atlas |
| Fira Sans | `assets/fonts` (SIL Open Font License, `OFL.txt` next to it) | The default font |
| vk-bootstrap | Downloaded by CMake | Shortens instance, device and swapchain setup |
| Box2D 3.1.1 | `third_party/box2d` (source, built with the project; MIT license in its `LICENSE`) | 2D rigid-body physics: bodies, collisions, gravity |

## 11. How to add things

| You want to | Change |
|---|---|
| Add an object | Push an `Entity` in the `Game` constructor in `game/Game.cpp` |
| Give it a picture | Put the image in `assets/textures/` and set the entity's `texture` to `"textures/name.png"`. PNG transparency is supported |
| Draw pixel art crisp | Set the entity's `filter` to `TextureFilter::Nearest`. The default, `Linear`, smooths the image |
| Free a level's textures | Call `renderer_.unloadTexture("textures/name.png")` from `Application`. It is safe while frames are in flight |
| Put it in front of or behind others | Set the entity's `layer`. Higher layers draw on top; equal layers keep scene order |
| Fit a picture to a fixed size | Set the entity's `fit`. `KeepAspect` (default) widens the quad to the image's proportions; `Crop` keeps the quad's size and shows the middle of the image; `Stretch` squeezes the whole image in |
| Make it fall and collide | Create it with `addBox(name, transform, BodyType::Dynamic, color, texture)` in `Game`. It uses `TextureFit::Crop`, so the drawn box is the collision box. `BodyType::Static` makes ground and walls. The transform's scale is the collision box's size |
| Make a moving platform | Create it as `BodyType::Kinematic` and give it a velocity once, as the left platform does with `b2Body_SetAngularVelocity`. To move back and forth, change the velocity when it reaches an end, as `Game::update` does for the right platform. It ignores gravity and hits but carries and pushes what touches it. Do not set its `transform`; read it back like a dynamic body |
| Push a physics object | For a one-off kick, call Box2D on the entity's `body`, such as `b2Body_ApplyLinearImpulseToCenter(entity.body, {0, -5}, true)`. For a steady push, apply a force inside the `beforeStep` callback of `Physics::update`, as Mario does: Box2D clears forces after every step. Do not set its `transform`; the body overwrites it after every step |
| Give a body another shape | Pass its corners to `Physics::addPolygon`: it runs `b2ComputeHull`, then `b2MakePolygon`. Any convex shape of up to 8 corners works |
| Make a body match its picture | `Silhouette::convexOutline(path, 8)` finds the outline of the picture's visible pixels, in texture coordinates. Turn them into body corners with `(uv - 0.5f) * size` and pass them to `Physics::addPolygon`, as Mario does. Without it, the transparent parts of the picture collide too, and the character seems to float |
| Change gravity | `GRAVITY` in `game/Physics.hpp`. Positive y is down |
| Move it every frame | Change its `transform` in `Game::update()`, multiplying speeds by `deltaSeconds` |
| Use a new key | Add it to `Key` in `core/Input.hpp` and to the switch in `core/Input.cpp` |
| Add a field to entities, like velocity | Add it to `Entity` in `game/Scene.hpp` |
| Pan or zoom the view | Change `camera_.position` or `camera_.zoom` in `Game::update()` |
| Change an object's size | Set `transform.scale`. At scale 1 a sprite is 1 world unit tall and as wide as its image's proportions; the screen is 2 units tall at zoom 1 |
| Add a shader | Put it in `shaders/` and list it in `SHADER_SOURCES` in `CMakeLists.txt` |
| Draw text | Push a `TextDraw` into `frame.texts` in `Game::buildFrame()`. `TextSpace::Screen` uses window pixels for HUDs; `TextSpace::World` moves with the camera. Text draws on top of every quad |
| Outline text | Set the `TextDraw`'s `outlineWidth` (same units as `size`) and `outlineColor` |
| Use another font | Put the `.ttf` in `assets/fonts/` and set the `TextDraw`'s `font` to `"fonts/name.ttf"` |
| Tint or fade a sprite | Set the `QuadDraw`'s `color`. White is unchanged; alpha below 1 makes it see-through |
| Draw something other than quads | Extend `FrameData` with a new draw type and teach `Renderer` to draw it |
