// Input translates the game's Key names into GLFW key codes. Keeping the
// mapping here means game code never depends on GLFW.
#include "core/Input.hpp"

#include "core/Window.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace
{
int toGlfwKey(Key key)
{
    switch (key)
    {
    case Key::Left:
        return GLFW_KEY_LEFT;
    case Key::Right:
        return GLFW_KEY_RIGHT;
    case Key::Up:
        return GLFW_KEY_UP;
    case Key::Down:
        return GLFW_KEY_DOWN;
    case Key::Space:
        return GLFW_KEY_SPACE;
    case Key::Escape:
        return GLFW_KEY_ESCAPE;
    case Key::R:
        return GLFW_KEY_R;
    case Key::F11:
        return GLFW_KEY_F11;
    }
    return GLFW_KEY_UNKNOWN;
}
} // namespace

// GLFW updates key states during Window::pollEvents(), so this reports the
// state as of the start of the current frame.
bool Input::isDown(Key key) const
{
    return glfwGetKey(window_.handle(), toGlfwKey(key)) == GLFW_PRESS;
}
