// Window wraps GLFW, the library that creates the operating system window
// and reports keyboard and resize events.
#include "core/Window.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <stdexcept>

Window::Window(int width, int height, const std::string &title)
{
    // GLFW supplies the native window only; Vulkan owns all rendering.
    if (!glfwInit())
        throw std::runtime_error("GLFW initialization failed");
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    window_ = glfwCreateWindow(width, height, title.c_str(), nullptr, nullptr);
    if (!window_)
    {
        glfwTerminate();
        throw std::runtime_error("Window creation failed");
    }
    // GLFW callbacks are plain C functions with no "this" pointer. Storing
    // this object in the window lets the callback find it again.
    glfwSetWindowUserPointer(window_, this);
    glfwSetFramebufferSizeCallback(window_, framebufferResizeCallback);
}

Window::~Window()
{
    if (window_)
        glfwDestroyWindow(window_);
    glfwTerminate();
}

bool Window::shouldClose() const
{
    return glfwWindowShouldClose(window_);
}

void Window::requestClose()
{
    glfwSetWindowShouldClose(window_, GLFW_TRUE);
}

// Processes pending OS messages without waiting. Must run every frame or
// the OS marks the window as not responding.
void Window::pollEvents()
{
    glfwPollEvents();
}

// Sleeps until at least one OS message arrives. Used while minimized so the
// program does not spin at 100% CPU with nothing to draw.
void Window::waitEvents()
{
    glfwWaitEvents();
}

// The framebuffer size is in pixels, which can differ from the window size
// in screen units on high-DPI displays. Vulkan needs pixels.
void Window::framebufferSize(uint32_t &width, uint32_t &height) const
{
    int w = 0;
    int h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    width = static_cast<uint32_t>(w);
    height = static_cast<uint32_t>(h);
}

bool Window::isMinimized() const
{
    uint32_t width = 0;
    uint32_t height = 0;
    framebufferSize(width, height);
    return width == 0 || height == 0;
}

float Window::aspectRatio() const
{
    uint32_t width = 0;
    uint32_t height = 0;
    framebufferSize(width, height);
    if (width == 0 || height == 0)
        return 1.0f;
    return static_cast<float>(width) / static_cast<float>(height);
}

bool Window::consumeResized()
{
    bool wasResized = resized_;
    resized_ = false;
    return wasResized;
}

// Called by GLFW during pollEvents() whenever the framebuffer size changes.
// It only sets a flag; the main loop decides when to act on it.
void Window::framebufferResizeCallback(GLFWwindow *window, int, int)
{
    auto *self = static_cast<Window *>(glfwGetWindowUserPointer(window));
    self->resized_ = true;
}
