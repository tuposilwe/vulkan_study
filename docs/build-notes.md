# Build notes

## Configure, build and run the project

```powershell
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-mingw
.\build-mingw\bin\VulkanEngine.exe



cmake --build build-mingw --clean-first
```

This is a **Debug** build, the default. It turns on the Vulkan validation layers, which check every call and print mistakes, and it compiles without optimization so the debugger shows every variable.

## Release build

```powershell
cmake -S . -B build-mingw-release -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw-release
.\build-mingw-release\bin\VulkanEngine.exe
```

Release compiles with optimization and `NDEBUG`, which turns validation off. It uses its own build folder, so switching between the two never forces a full rebuild. In VS Code, use the "CMake: build release" and "Run VulkanEngine (release)" tasks.

The startup output says which mode is running: `Validation layers: on` or `off`.

### What validation costs

Measured on a Quadro K620 with the current scene, 6-second runs:

| Build | Validation | Frames per second |
|---|---|---|
| Debug | on | 1350 |
| Debug | off | 1687 |
| Release | off | 1697 |
| Release | on | 1420 |

Validation adds about 20% to each frame here, about 0.15 ms. It checks every Vulkan call, so its cost grows with the number of calls. Startup is about 1.2 seconds either way. Synchronization validation (`VK_LAYER_VALIDATE_SYNC=1`) is much heavier and adds seconds to startup; turn it on only when hunting a synchronization bug.

### Overriding the default

The environment variable `VULKAN_STUDY_VALIDATION` overrides the build type:

```powershell
$env:VULKAN_STUDY_VALIDATION = "1"   # check a Release build, for example to chase a bug that only shows there
$env:VULKAN_STUDY_VALIDATION = "0"   # run a Debug build at full speed
Remove-Item Env:VULKAN_STUDY_VALIDATION   # back to the build's default
```

Validation is only *requested*: on a PC without the Vulkan SDK the layers are missing, and the program simply runs without them. With validation off, the `VK_EXT_debug_utils` extension is still turned on when available, so RenderDoc captures keep their object names and labels.

## Runtime libraries

The MinGW C++ runtime is linked statically (`-static` in CMakeLists.txt), so the executable needs only system DLLs and `vulkan-1.dll`. Without this it loads `libstdc++-6.dll` from the first folder on PATH. In Git Bash that is Git's own older copy, which lacks functions this project uses, such as `std::jthread`. The program then exits at once with code 127 and prints nothing.

## Build and install GLFW from source

A prebuilt copy already lives in third_party/glfw. These steps rebuild it.

```powershell
cd C:\libs\glfw-3.5.1
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_INSTALL_PREFIX=C:/libs/glfw-install
cmake --build build --target install
```
