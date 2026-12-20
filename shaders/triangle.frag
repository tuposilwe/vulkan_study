#version 450

// nonuniformEXT lets neighbouring pixels in one draw call use different
// array indices. Without it, every pixel in a draw must use the same index.
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 fragUV;
layout(location = 1) flat in uint fragTextureIndex;
layout(location = 2) flat in uint fragSamplerIndex;

// Both array sizes are specialization constants. Their real values come
// from the Renderer when the pipeline is built, so C++ is the only place
// the numbers are set. The 1s here are just placeholder defaults.
layout(constant_id = 0) const uint MAX_TEXTURES = 1;
layout(constant_id = 1) const uint SAMPLER_COUNT = 1;

// Every loaded texture, in one array. Images and samplers are separate:
// texture2D holds only pixels, sampler holds only filtering settings, and
// the shader pairs them when it samples. Entries that were never filled are
// allowed because the binding is "partially bound".
layout(set = 1, binding = 0) uniform texture2D textures[MAX_TEXTURES];
// A few samplers shared by every texture: 0 is linear, 1 is nearest.
layout(set = 1, binding = 1) uniform sampler samplers[SAMPLER_COUNT];

layout(location = 0) out vec4 outColor;

void main()
{
    // Pair this quad's image with its sampler, then sample at the UV.
    outColor = texture(sampler2D(textures[nonuniformEXT(fragTextureIndex)],
                                 samplers[nonuniformEXT(fragSamplerIndex)]),
                       fragUV);
}
