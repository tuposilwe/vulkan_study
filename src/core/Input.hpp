#pragma once

class Window;

// Keys the game cares about. Game code uses these names, so it never needs
// to include GLFW. Add a key here and in Input.cpp when the game needs it.
enum class Key
{
    Left,
    Right,
    Up,
    Down,
    Space,
    Escape,
    R,
    F11,
};

// Reads the current keyboard state from the window.
class Input
{
public:
    explicit Input(const Window &window) : window_(window) {}

    bool isDown(Key key) const;

private:
    const Window &window_;
};
