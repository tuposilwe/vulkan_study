#version 450

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragUV;

// The camera matrix is shared by every object drawn this frame. The CPU
// writes it into a uniform buffer once per frame.
layout(set = 0, binding = 0) uniform CameraUniform
{
    mat4 viewProjection;
} camera;

// The model matrix places one quad in the world. It changes for every draw,
// so it is sent as a push constant instead of a uniform buffer.
layout(push_constant) uniform PushConstants
{
    mat4 model;
} push;

// The quad has four unique corners in normalized device coordinates.
// x and y range from -1.0 to 1.0, so this creates a quad centered on the screen.
vec2 positions[4] = vec2[](
    vec2(-0.5, -0.5), // vertex 0: bottom-left
    vec2( 0.5, -0.5), // vertex 1: bottom-right
    vec2( 0.5,  0.5), // vertex 2: top-right
    vec2(-0.5,  0.5)  // vertex 3: top-left
);

// Texture coordinates map the full image onto the quad.
vec2 textureCoordinates[4] = vec2[](
    vec2(0.0, 0.0), // bottom-left
    vec2(1.0, 0.0), // bottom-right
    vec2(1.0, 1.0), // top-right
    vec2(0.0, 1.0)  // top-left
);

// Each position has a matching color at the same array index.
// The fragment shader smoothly interpolates these colors across the quad.
vec3 colors[4] = vec3[](
    vec3(1.0, 0.0, 0.0), // vertex 0: red
    vec3(0.0, 1.0, 0.0), // vertex 1: green
    vec3(0.0, 0.0, 1.0), // vertex 2: blue
    vec3(1.0, 1.0, 0.0)  // vertex 3: yellow
);

void main()
{
    // gl_VertexIndex is supplied by Vulkan. With indexed drawing, it is the
    // current value from the index buffer: 0, 1, 2, 0, 2, 3.
    // The model matrix moves, rotates and scales the quad. The camera
    // matrix then maps world positions to the screen. The vec2 position is
    // expanded to (x, y, z, w) first.
    gl_Position = camera.viewProjection * push.model *
        vec4(positions[gl_VertexIndex], 0.0, 1.0);

    // Pass the selected vertex color to the fragment shader.
    fragColor = colors[gl_VertexIndex];
    fragUV = textureCoordinates[gl_VertexIndex];
}
