#version 450

layout(location = 0) out vec3 fragColor;

// A quad is made from two triangles.
// With triangle-list topology, every group of three vertices is one triangle:
// vertices 0, 1, 2 form the first triangle, and vertices 3, 4, 5 form the second.
vec2 positions[6] = vec2[](
    // First triangle: bottom-left, bottom-right, top-right.
    vec2(-0.5, -0.5),
    vec2( 0.5, -0.5),
    vec2( 0.5,  0.5),
    // Second triangle: bottom-left, top-right, top-left.
    vec2(-0.5, -0.5),
    vec2( 0.5,  0.5),
    vec2(-0.5,  0.5)
);

// Each vertex also has a color. The fragment shader interpolates these colors
// across the surface of both triangles.
vec3 colors[6] = vec3[](
    vec3(1.0, 0.0, 0.0),
    vec3(0.0, 1.0, 0.0),
    vec3(0.0, 0.0, 1.0),
    vec3(1.0, 0.0, 0.0),
    vec3(0.0, 0.0, 1.0),
    vec3(1.0, 1.0, 0.0)
);

void main()
{
    gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
    fragColor = colors[gl_VertexIndex];
}
