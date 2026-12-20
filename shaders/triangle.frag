#version 450

// nonuniformEXT lets neighbouring pixels in one draw call use different
// array indices. Without it, every pixel in a draw must use the same index.
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 fragUV;
layout(location = 1) flat in uint fragTextureIndex;

// The array size is a specialization constant. Its real value comes from
// Renderer::MAX_TEXTURES when the pipeline is built, so C++ is the only
// place the number is set. The 1 here is just a placeholder default.
layout(constant_id = 0) const uint MAX_TEXTURES = 1;

// Every loaded texture, in one array. Entries that were never filled are
// allowed because the binding is "partially bound"; the CPU only sends
// indices it filled.
layout(set = 1, binding = 0) uniform sampler2D textures[MAX_TEXTURES];

layout(location = 0) out vec4 outColor;

void main()
{
    // Look up this quad's texture, then sample it at the interpolated UV.
    outColor = texture(textures[nonuniformEXT(fragTextureIndex)], fragUV);
}
