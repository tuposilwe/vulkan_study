#version 450

// nonuniformEXT lets neighbouring pixels in one draw call use different
// array indices. Without it, every pixel in a draw must use the same index.
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 fragUV;
layout(location = 1) flat in uint fragTextureIndex;

// Every loaded texture, in one array. Entries that were never filled are
// allowed because the binding is "partially bound"; the CPU only sends
// indices it filled. The size must match Renderer::MAX_TEXTURES.
layout(set = 1, binding = 0) uniform sampler2D textures[256];

layout(location = 0) out vec4 outColor;

void main()
{
    // Look up this quad's texture, then sample it at the interpolated UV.
    outColor = texture(textures[nonuniformEXT(fragTextureIndex)], fragUV);
}
