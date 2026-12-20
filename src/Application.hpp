#pragma once

// Application is the glue between the layers. It is the only class that
// knows about the window, the renderer and the game at the same time.

#include "core/Input.hpp"
#include "core/Window.hpp"
#include "game/Game.hpp"
#include "renderer/Renderer.hpp"

// Connects the pieces and runs the main loop:
// read input, update the game, draw the frame.
class Application
{
public:
    Application();
    void run();

private:
    // Declared in creation order. The renderer is destroyed before the
    // window because its Vulkan surface belongs to that window.
    Window window_;
    Input input_;
    Renderer renderer_;
    Game game_;
    // F11 toggles full screen once per press, not once per frame while held.
    bool fullscreenKeyWasDown_ = false;
};
