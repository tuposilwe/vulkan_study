#version 450

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragUV;

// Set 1 holds the texture of the object being drawn. Set 0 holds data
// shared by the whole frame, such as the camera.
layout(set = 1, binding = 0) uniform sampler2D textureSampler;

layout(location = 0) out vec4 outColor;

void main()
{
    // Use the interpolated UV coordinate to look up the corresponding pixel.
    // The texture is displayed with its original colors and is not tinted
    // by the old per-vertex quad colors.
    outColor = texture(textureSampler, fragUV);
}
