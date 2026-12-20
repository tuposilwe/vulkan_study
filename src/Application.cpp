#include "Application.hpp"

#include "core/Timer.hpp"

namespace
{
// The window's drawable size in pixels. Zero while minimized.
glm::vec2 windowSize(const Window &window)
{
    uint32_t width = 0;
    uint32_t height = 0;
    window.framebufferSize(width, height);
    return {static_cast<float>(width), static_cast<float>(height)};
}
} // namespace

// Members are constructed in the order they are declared in the header:
// window, input, renderer, game. The renderer needs the window to create its
// Vulkan surface, so the window must come first.
Application::Application()
    : window_(1280, 720, "Vulkan Study"),
      input_(window_),
      renderer_(window_)
{
    // Load every texture the starting scene uses now, so the first frames
    // do not pause to read image files.
    for (const QuadDraw &quad : game_.buildFrame(windowSize(window_)).quads)
        renderer_.preloadTexture(quad.texture);
}

// The main loop. Each pass: handle OS events, update the game, draw.
// docs/architecture.md section 4 has a diagram of this loop.
void Application::run()
{
    Timer timer;
    while (!window_.shouldClose() && !game_.wantsToQuit())
    {
        window_.pollEvents();

        // F11 switches between window and full screen. This belongs to the
        // application, not the game: it is about the window, and works the
        // same whatever game runs in it.
        bool fullscreenKeyDown = input_.isDown(Key::F11);
        if (fullscreenKeyDown && !fullscreenKeyWasDown_)
            window_.toggleFullscreen();
        fullscreenKeyWasDown_ = fullscreenKeyDown;

        // A minimized window has no pixels to draw into.
        if (window_.isMinimized())
        {
            window_.waitEvents();
            continue;
        }
        // The swapchain must match the window size before drawing again.
        if (window_.consumeResized())
            renderer_.onResize();

        // Seconds since the last frame. The game multiplies speeds by this
        // so movement is the same at any frame rate.
        float deltaSeconds = timer.tick();

        // The game changes its state, then describes what to draw as plain
        // data. The renderer turns that description into GPU work.
        game_.update(deltaSeconds, input_);
        renderer_.drawFrame(game_.buildFrame(windowSize(window_)));
    }

    // The GPU may still be drawing the last frames. Wait for it before the
    // destructors start freeing resources it uses.
    renderer_.waitIdle();
}
