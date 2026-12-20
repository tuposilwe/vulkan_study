#version 450

// Draws textured quads with instancing. One draw call draws every quad: the
// GPU runs this shader 6 times per quad (two triangles) for N quads, and
// gl_InstanceIndex says which quad the current vertex belongs to.

layout(location = 0) out vec2 fragUV;
// "flat" means the value is not interpolated across the triangle. Every pixel
// of a quad gets exactly its quad's texture index.
layout(location = 1) flat out uint fragTextureIndex;
layout(location = 2) flat out uint fragSamplerIndex;

// The camera matrix is shared by every quad drawn this frame. The CPU writes
// it into a uniform buffer once per frame.
layout(set = 0, binding = 0) uniform CameraUniform
{
    mat4 viewProjection;
} camera;

// Per-quad data. Must match InstanceData in src/renderer/Renderer.hpp:
// std430 rounds the struct up to 80 bytes, a multiple of the mat4's 16-byte
// alignment, so two padding values follow the indices.
struct Instance
{
    mat4 model;          // position, rotation, scale and image proportions
    uint textureIndex;   // which entry of the texture array to sample
    uint samplerIndex;   // which shared sampler: 0 linear, 1 nearest
    uint pad0;
    uint pad1;
};

// A storage buffer can be large and is indexed freely, unlike push
// constants. The CPU fills one entry per quad every frame.
layout(std430, set = 0, binding = 1) readonly buffer InstanceBuffer
{
    Instance instances[];
};

// The four corners of a unit quad, centered on the origin.
vec2 positions[4] = vec2[](
    vec2(-0.5, -0.5), // corner 0
    vec2( 0.5, -0.5), // corner 1
    vec2( 0.5,  0.5), // corner 2
    vec2(-0.5,  0.5)  // corner 3
);

// Texture coordinates map the full image onto the quad.
vec2 textureCoordinates[4] = vec2[](
    vec2(0.0, 0.0),
    vec2(1.0, 0.0),
    vec2(1.0, 1.0),
    vec2(0.0, 1.0)
);

void main()
{
    // gl_VertexIndex comes from the index buffer: 0, 1, 2, 0, 2, 3.
    // gl_InstanceIndex counts quads: 0, 1, 2, ... up to the instance count.
    Instance instance = instances[gl_InstanceIndex];

    // The model matrix places this quad in the world, then the camera
    // matrix maps world positions to the screen.
    gl_Position = camera.viewProjection * instance.model *
        vec4(positions[gl_VertexIndex], 0.0, 1.0);

    fragUV = textureCoordinates[gl_VertexIndex];
    fragTextureIndex = instance.textureIndex;
    fragSamplerIndex = instance.samplerIndex;
}
