#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// Where an object is, how it is turned and how big it is, in 2D.
struct Transform
{
    glm::vec2 position{0.0f, 0.0f};
    float rotation = 0.0f; // radians, counter-clockwise around the Z axis
    glm::vec2 scale{1.0f, 1.0f};

    // Builds the model matrix: scale first, then rotate, then move.
    glm::mat4 matrix() const
    {
        glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(position, 0.0f));
        m = glm::rotate(m, rotation, glm::vec3(0.0f, 0.0f, 1.0f));
        return glm::scale(m, glm::vec3(scale, 1.0f));
    }
};
