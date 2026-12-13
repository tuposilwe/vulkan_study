#version 450

layout(location = 0) out vec3 fragColor;

// The quad has four unique corners in normalized device coordinates.
// x and y range from -1.0 to 1.0, so this creates a quad centered on the screen.
vec2 positions[4] = vec2[](
    vec2(-0.5, -0.5), // vertex 0: bottom-left
    vec2( 0.5, -0.5), // vertex 1: bottom-right
    vec2( 0.5,  0.5), // vertex 2: top-right
    vec2(-0.5,  0.5)  // vertex 3: top-left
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
    // The vec2 position is expanded to (x, y, z, w) for gl_Position.
    gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);

    // Pass the selected vertex color to the fragment shader.
    fragColor = colors[gl_VertexIndex];
}
