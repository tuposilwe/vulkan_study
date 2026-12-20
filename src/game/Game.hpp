#pragma once

#include "game/Camera.hpp"
#include "game/Scene.hpp"
#include "renderer/FrameData.hpp"

class Input;

// Game rules and state. This is where gameplay code goes: add entities in
// the constructor, change them in update(), and they are drawn automatically.
// This class never touches Vulkan: it updates the scene and then describes
// what to draw as a FrameData.
class Game
{
public:
    Game();

    void update(float deltaSeconds, const Input &input);
    // aspectRatio is the window's width divided by its height. The camera
    // needs it so the picture is not stretched to the window's shape.
    FrameData buildFrame(float aspectRatio) const;
    bool wantsToQuit() const { return wantsToQuit_; }

private:
    Scene scene_;
    Camera camera_;
    bool wantsToQuit_ = false;
};
