#pragma once

#include "game/Transform.hpp"
#include "renderer/FrameData.hpp"

#include <string>
#include <vector>

// Anything that exists in the game world. Add fields here, such as velocity
// or health, as the game needs them.
struct Entity
{
    std::string name;
    Transform transform;
    // Image under the assets folder, such as "textures/krita.jfif".
    // Leave it empty to draw a plain white quad.
    std::string texture;
    // Linear for smooth images, Nearest for crisp pixel art.
    TextureFilter filter = TextureFilter::Linear;
    // Draw order. Higher layers are drawn later, so they appear on top.
    // Entities on the same layer keep the order they have in the scene.
    int layer = 0;
};

// All entities in the current level.
struct Scene
{
    std::vector<Entity> entities;

    Entity *find(const std::string &name)
    {
        for (Entity &entity : entities)
            if (entity.name == name)
                return &entity;
        return nullptr;
    }

    const Entity *find(const std::string &name) const
    {
        for (const Entity &entity : entities)
            if (entity.name == name)
                return &entity;
        return nullptr;
    }
};
