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
    // Where a round stands. Mario only listens to the keys while Playing.
    enum class RoundState
    {
        Playing,
        Over,
    };

    // Clears the world and builds it again: ground, trampoline, platforms
    // and Mario at his start. Then resets the score and the clock and
    // places the first gem.
    void startRound();
    // Moves the gem to a random spot, not too close to Mario.
    void placeGem();
    // Adds a box to the scene, with a physics body, and returns it. With a
    // texture, the box shows the middle of the image (TextureFit::Crop), so
    // what is drawn matches the collision box exactly. The reference is
    // only good until the next entity is added.
    Entity &addBox(const std::string &name, const Transform &transform, BodyType type, glm::vec4 color,
                   const std::string &texture = "", float restitution = 0.1f);
    // Drops a box of random size and angle from above the screen, often
    // right above Mario.
    void dropBox();
    // Copies every moving body's position into its entity, counts down
    // lifetimes, and removes entities that expired or fell out of the world.
    void syncPhysics(float deltaSeconds);
    // Puts Mario back at his start, at rest.
    void resetMario();

    // Declared before the scene, so it is destroyed after it: entities only
    // hold body ids, but nothing should outlive the world it points into.
    Physics physics_;
    Scene scene_;
    Camera camera_;
    bool wantsToQuit_ = false;
    // R restarts once per press, not once per frame while held.
    bool restartWasDown_ = false;
    // Time since the last box drop.
    float dropSeconds_ = 0.0f;
    int boxCount_ = 0;
    // The player, Mario: a dynamic body pushed by the arrow keys. Its
    // transform follows the body after every physics update.
    Transform mario_;
    b2BodyId marioBody_ = b2_nullBodyId;
    // The platform that slides left and right; update() reverses it.
    b2BodyId rightPlatformBody_ = b2_nullBodyId;
    // The lift near the right edge, moving up and down; update() reverses it.
    b2BodyId liftBody_ = b2_nullBodyId;
    // The launch pad in the middle, and how long it stays lit after a
    // launch.
    b2BodyId trampolineBody_ = b2_nullBodyId;
    float trampolineFlashSeconds_ = 0.0f;
    // Random sizes, angles and positions for boxes and gems. A fixed seed
    // gives the same sequence every run, which helps when debugging.
    std::mt19937 random_{12345};

    // The round: collect as many gems as possible before the clock runs
    // out. Each gem adds time; falling out of the world takes some away.
    RoundState state_ = RoundState::Playing;
    int score_ = 0;
    // The best score since the game started, and whether the last round
    // beat it.
    int bestScore_ = 0;
    bool newBest_ = false;
    float secondsLeft_ = 0.0f;
    // Where the one gem on screen is, in world meters.
    glm::vec2 gem_{0.0f};
    // Count down while the "+4 s" and "-5 s" notes are shown.
    float bonusFlashSeconds_ = 0.0f;
    float penaltyFlashSeconds_ = 0.0f;
    // Seconds since the game started, for the gem's spin and pulse.
    float animationSeconds_ = 0.0f;

    // Frames per second, counted over half a second so the number on screen
    // is readable instead of changing every frame.
    float fpsSeconds_ = 0.0f;
    int fpsFrames_ = 0;
    std::string fpsText_ = "FPS: -";
};
