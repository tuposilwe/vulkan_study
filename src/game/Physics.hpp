#pragma once

#include "game/Transform.hpp"

#include <box2d/box2d.h>

#include <functional>
#include <vector>

// How an entity takes part in the physics simulation.
enum class BodyType
{
    None,    // not simulated: moved only by game code
    Static,  // never moves, but others collide with it: ground, walls
    Dynamic, // falls, collides, is pushed around: crates, debris
    // Moves at the velocity the game gives it, ignoring gravity and hits,
    // but carries and pushes dynamic bodies: moving platforms, doors
    Kinematic,
};

// Owns the Box2D world: every body, the gravity, and the simulation clock.
//
// Box2D works in meters, kilograms and seconds, and is most accurate for
// objects between about 0.1 and 10 meters. One world unit here is one meter;
// the camera's zoom decides how many meters fit on screen.
//
// The world's y axis points down, like the screen (see Camera), so gravity
// is a positive y. Box2D does not care which way is up; it only follows the
// gravity vector. Rotations use the same convention as Transform, so angles
// are copied across unchanged.
class Physics
{
public:
    Physics();
    ~Physics();

    Physics(const Physics &) = delete;
    Physics &operator=(const Physics &) = delete;

    // Creates a box-shaped body where the transform says: its position,
    // its rotation, and its scale as the box's full width and height. That
    // matches the drawn quad for untextured sprites and square images.
    // Wider images are drawn wider by their aspect ratio, so give them a
    // matching scale.x if their collision box should match the picture.
    b2BodyId addBox(const Transform &transform, BodyType type, float friction = 0.6f,
                    float restitution = 0.1f);
    // Creates a body with any convex shape. corners are in the body's own
    // space, in meters: the transform moves and turns them, but its scale is
    // not applied. 3 to 8 corners (Box2D's limit); extra corners and the
    // order do not matter, Box2D keeps the convex outline. Falls back to
    // addBox if the corners do not make a usable shape.
    b2BodyId addPolygon(const Transform &transform, const std::vector<glm::vec2> &corners, BodyType type,
                        float friction = 0.6f, float restitution = 0.1f);
    // Destroys the body and its shapes.
    void removeBody(b2BodyId body);

    // Advances the simulation to the current time in fixed steps of
    // STEP_SECONDS. Call once per frame with the frame's delta time.
    //
    // beforeStep runs before every step. Apply forces there, not once per
    // frame: Box2D clears forces after each step, and a frame can take zero,
    // one or several steps. A force applied per frame would be too strong at
    // high frame rates (several frames add up before one step) and missing
    // from the extra steps at low ones.
    void update(float deltaSeconds, const std::function<void()> &beforeStep = {});

    // Copies a body's position and rotation into a transform. Scale is not
    // touched: bodies do not change size.
    static void readTransform(b2BodyId body, Transform &transform);
    // True while the two bodies touch: Box2D keeps a contact between them
    // with at least one contact point. Box2D also keeps contacts for shapes
    // that are merely close, with no points, so those do not count.
    static bool touching(b2BodyId a, b2BodyId b);

private:
    // A fixed step keeps the simulation the same at any frame rate: 60 steps
    // per simulated second whether the game draws 30 or 1000 frames. A
    // varying step would make stacks jitter and results unrepeatable.
    static constexpr float STEP_SECONDS = 1.0f / 60.0f;
    // Box2D splits each step into sub-steps to solve contacts more
    // accurately. 4 is its recommended value.
    static constexpr int SUB_STEPS = 4;
    // After a long stall, catch up at most this many steps in one frame.
    // Otherwise a slow frame causes more steps, which make the next frame
    // slower still.
    static constexpr int MAX_STEPS_PER_FRAME = 5;
    // Earth gravity, in meters per second squared, pointing down (+y).
    static constexpr float GRAVITY = 9.81f;

    // Creates the body itself, without shapes.
    b2BodyId createBody(const Transform &transform, BodyType type);
    // Attaches a polygon shape with this project's default density.
    static void attachPolygon(b2BodyId body, const b2Polygon &polygon, float friction, float restitution);

    b2WorldId world_{};
    // Time not yet simulated, less than one step.
    float accumulator_ = 0.0f;
};
