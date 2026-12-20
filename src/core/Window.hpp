#pragma once

#include <cstdint>
#include <string>

struct GLFWwindow;

// Owns the GLFW window. Vulkan does all rendering, so no OpenGL context is
// created. Other code asks this class about size and resize events instead
// of calling GLFW directly.
class Window
{
public:
    Window(int width, int height, const std::string &title);
    ~Window();

    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    bool shouldClose() const;
    void requestClose();
    void pollEvents();
    void waitEvents();

    // Framebuffer size in pixels. It is zero while the window is minimized.
    void framebufferSize(uint32_t &width, uint32_t &height) const;
    bool isMinimized() const;
    // Width divided by height of the framebuffer. Returns 1 while minimized.
    float aspectRatio() const;

    // Returns true once after the framebuffer size changed.
    bool consumeResized();

    GLFWwindow *handle() const { return window_; }

private:
    static void framebufferResizeCallback(GLFWwindow *window, int width, int height);

    GLFWwindow *window_ = nullptr;
    bool resized_ = false;
};
