# Build notes

## Configure, build and run the project

```powershell
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-mingw
.\build-mingw\bin\VulkanEngine.exe
```

The MinGW C++ runtime is linked statically (`-static` in CMakeLists.txt), so the executable needs only system DLLs and `vulkan-1.dll`. Without this it loads `libstdc++-6.dll` from the first folder on PATH. In Git Bash that is Git's own older copy, which lacks functions this project uses, such as `std::jthread`. The program then exits at once with code 127 and prints nothing.

## Build and install GLFW from source

A prebuilt copy already lives in third_party/glfw. These steps rebuild it.

```powershell
cd C:\libs\glfw-3.5.1
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_INSTALL_PREFIX=C:/libs/glfw-install
cmake --build build --target install
```
