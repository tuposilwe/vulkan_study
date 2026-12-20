// Physics wraps the parts of Box2D the game uses: one world, box bodies,
// and a fixed-step clock.
#include "game/Physics.hpp"

#include <algorithm>
#include <vector>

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

b2BodyId Physics::createBody(const Transform &transform, BodyType type)
{
    // A body is a position, rotation and velocity. Its shapes, attached
    // afterwards, give it a size, a mass and a surface.
    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = type == BodyType::Dynamic     ? b2_dynamicBody
                   : type == BodyType::Kinematic ? b2_kinematicBody
                                                 : b2_staticBody;
    bodyDef.position = b2Vec2{transform.position.x, transform.position.y};
    bodyDef.rotation = b2MakeRot(transform.rotation);
    return b2CreateBody(world_, &bodyDef);
}

void Physics::attachPolygon(b2BodyId body, const b2Polygon &polygon, float friction, float restitution)
{
    // Density 1 means 1 kg per square meter, so a 1x1 box weighs 1 kg.
    // Static bodies ignore mass.
    b2ShapeDef shapeDef = b2DefaultShapeDef();
    shapeDef.density = 1.0f;
    shapeDef.material.friction = friction;
    shapeDef.material.restitution = restitution;
    b2CreatePolygonShape(body, &shapeDef, &polygon);
}

b2BodyId Physics::addBox(const Transform &transform, BodyType type, float friction, float restitution)
{
    b2BodyId body = createBody(transform, type);
    // b2MakeBox takes half sizes.
    attachPolygon(body, b2MakeBox(transform.scale.x * 0.5f, transform.scale.y * 0.5f), friction, restitution);
    return body;
}

b2BodyId Physics::addPolygon(const Transform &transform, const std::vector<glm::vec2> &corners, BodyType type,
                             float friction, float restitution)
{
    std::vector<b2Vec2> points;
    for (size_t i = 0; i < corners.size() && i < B2_MAX_POLYGON_VERTICES; ++i)
        points.push_back(b2Vec2{corners[i].x, corners[i].y});
    // Box2D builds polygons from a convex hull: any set of points, from
    // which it keeps the outline and puts it in the order it needs. An
    // empty hull means the points were too few, too close together or all
    // in a line.
    b2Hull hull = b2ComputeHull(points.data(), static_cast<int>(points.size()));
    if (hull.count == 0)
        return addBox(transform, type, friction, restitution);

    b2BodyId body = createBody(transform, type);
    attachPolygon(body, b2MakePolygon(&hull, 0.0f), friction, restitution);
    return body;
}

void Physics::removeBody(b2BodyId body)
{
    if (b2Body_IsValid(body))
        b2DestroyBody(body);
}

void Physics::update(float deltaSeconds, const std::function<void()> &beforeStep)
{
    // Frame times vary; the simulation step does not. Time builds up in the
    // accumulator, and whole steps are taken out of it. At 1000 frames per
    // second most frames take no step; at 30, each frame takes two.
    accumulator_ += deltaSeconds;
    int steps = 0;
    while (accumulator_ >= STEP_SECONDS && steps < MAX_STEPS_PER_FRAME)
    {
        if (beforeStep)
            beforeStep();
        b2World_Step(world_, STEP_SECONDS, SUB_STEPS);
        accumulator_ -= STEP_SECONDS;
        ++steps;
    }
    // If the cap was hit, drop the time that could not be simulated rather
    // than carrying a growing debt into the next frames.
    accumulator_ = std::min(accumulator_, STEP_SECONDS);
}

bool Physics::touching(b2BodyId a, b2BodyId b)
{
    // Box2D lists each body's contacts; look for one whose other body is b.
    int capacity = b2Body_GetContactCapacity(a);
    if (capacity == 0)
        return false;
    std::vector<b2ContactData> contacts(static_cast<size_t>(capacity));
    int count = b2Body_GetContactData(a, contacts.data(), capacity);
    for (int i = 0; i < count; ++i)
    {
        const b2ContactData &contact = contacts[static_cast<size_t>(i)];
        if (contact.manifold.pointCount == 0)
            continue;
        b2BodyId bodyA = b2Shape_GetBody(contact.shapeIdA);
        b2BodyId bodyB = b2Shape_GetBody(contact.shapeIdB);
        if (B2_ID_EQUALS(bodyA, b) || B2_ID_EQUALS(bodyB, b))
            return true;
    }
    return false;
}

void Physics::readTransform(b2BodyId body, Transform &transform)
{
    b2Vec2 position = b2Body_GetPosition(body);
    transform.position = {position.x, position.y};
    transform.rotation = b2Rot_GetAngle(b2Body_GetRotation(body));
}
