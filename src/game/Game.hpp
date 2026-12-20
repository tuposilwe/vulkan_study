#pragma once

#include "game/Camera.hpp"
#include "game/Physics.hpp"
#include "game/Scene.hpp"
#include "renderer/FrameData.hpp"

#include <random>
#include <string>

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
    // windowSize is the window's drawable size in pixels. The camera needs
    // its shape so the picture is not stretched, and screen-space text needs
    // it to place things relative to the right or bottom edge.
    FrameData buildFrame(glm::vec2 windowSize) const;
    bool wantsToQuit() const { return wantsToQuit_; }

private:
    // Adds a box to the scene, with a physics body. With a texture, the box
    // shows the middle of the image (TextureFit::Crop), so what is drawn
    // matches the collision box exactly.
    void addBox(const std::string &name, const Transform &transform, BodyType type, glm::vec4 color,
                const std::string &texture = "");
    // Drops a box of random size and angle from above the screen.
    void dropBox();
    // Copies every dynamic body's position into its entity, and removes
    // entities that fell out of the world.
    void syncPhysics();

    // Declared before the scene, so it is destroyed after it: entities only
    // hold body ids, but nothing should outlive the world it points into.
    Physics physics_;
    Scene scene_;
    Camera camera_;
    bool wantsToQuit_ = false;
    // Space drops one box per press, not one per frame while held.
    bool spaceWasDown_ = false;
    int boxCount_ = 0;
    // The player, Mario: a dynamic body pushed by the arrow keys. Its
    // transform follows the body after every physics update.
    Transform mario_;
    b2BodyId marioBody_ = b2_nullBodyId;
    // The platform that slides left and right; update() reverses it.
    b2BodyId rightPlatformBody_ = b2_nullBodyId;
    // Puts Mario back at his start, at rest.
    void resetMario();
    // Random sizes, angles and positions for dropped boxes. A fixed seed
    // gives the same sequence every run, which helps when debugging.
    std::mt19937 random_{12345};

    // Frames per second, counted over half a second so the number on screen
    // is readable instead of changing every frame.
    float fpsSeconds_ = 0.0f;
    int fpsFrames_ = 0;
    std::string fpsText_ = "FPS: -";
};
