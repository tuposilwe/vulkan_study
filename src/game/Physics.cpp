// Physics wraps the parts of Box2D the game uses: one world, box bodies,
// and a fixed-step clock.
#include "game/Physics.hpp"

#include <algorithm>

Physics::Physics()
{
    b2WorldDef worldDef = b2DefaultWorldDef();
    worldDef.gravity = b2Vec2{0.0f, GRAVITY};
    world_ = b2CreateWorld(&worldDef);
}

Physics::~Physics()
{
    // Destroys every body and shape in the world as well.
    b2DestroyWorld(world_);
}

b2BodyId Physics::addBox(const Transform &transform, BodyType type, float friction, float restitution)
{
    // A body is a position, rotation and velocity. Its shapes, attached
    // below, give it a size, a mass and a surface.
    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = type == BodyType::Dynamic ? b2_dynamicBody : b2_staticBody;
    bodyDef.position = b2Vec2{transform.position.x, transform.position.y};
    bodyDef.rotation = b2MakeRot(transform.rotation);
    b2BodyId body = b2CreateBody(world_, &bodyDef);

    // b2MakeBox takes half sizes. Density 1 means 1 kg per square meter,
    // so a 1x1 box weighs 1 kg. Static bodies ignore mass.
    b2Polygon box = b2MakeBox(transform.scale.x * 0.5f, transform.scale.y * 0.5f);
    b2ShapeDef shapeDef = b2DefaultShapeDef();
    shapeDef.density = 1.0f;
    shapeDef.material.friction = friction;
    shapeDef.material.restitution = restitution;
    b2CreatePolygonShape(body, &shapeDef, &box);
    return body;
}

void Physics::removeBody(b2BodyId body)
{
    if (b2Body_IsValid(body))
        b2DestroyBody(body);
}

void Physics::update(float deltaSeconds)
{
    // Frame times vary; the simulation step does not. Time builds up in the
    // accumulator, and whole steps are taken out of it. At 1000 frames per
    // second most frames take no step; at 30, each frame takes two.
    accumulator_ += deltaSeconds;
    int steps = 0;
    while (accumulator_ >= STEP_SECONDS && steps < MAX_STEPS_PER_FRAME)
    {
        b2World_Step(world_, STEP_SECONDS, SUB_STEPS);
        accumulator_ -= STEP_SECONDS;
        ++steps;
    }
    // If the cap was hit, drop the time that could not be simulated rather
    // than carrying a growing debt into the next frames.
    accumulator_ = std::min(accumulator_, STEP_SECONDS);
}

void Physics::readTransform(b2BodyId body, Transform &transform)
{
    b2Vec2 position = b2Body_GetPosition(body);
    transform.position = {position.x, position.y};
    transform.rotation = b2Rot_GetAngle(b2Body_GetRotation(body));
}
