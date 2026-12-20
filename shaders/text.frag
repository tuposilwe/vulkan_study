#version 450

// Draws text from a signed distance field (SDF) font atlas. It runs in the
// text pipeline, after the sprite pipeline, with the same vertex shader.
//
// Each atlas texel stores how far it is from the letter's outline instead
// of how much of it is covered (see src/renderer/Font.hpp). The GPU filters
// distances smoothly, so the outline can be found precisely at any size,
// and an outline around the letter is just a second, lower threshold.
#extension GL_EXT_nonuniform_qualifier : require

layout(location = 0) in vec2 fragUV;
layout(location = 1) flat in uint fragTextureIndex;
layout(location = 2) flat in uint fragSamplerIndex;
layout(location = 3) in vec4 fragColor;
layout(location = 4) flat in vec4 fragOutlineColor;
// How far outside the letter the outline reaches, in stored distance units
// (0..1). 0 means no outline. Computed on the CPU by Font::outlineDistance.
layout(location = 5) flat in float fragOutlineWidth;

// Set by the Renderer when the pipeline is built, like in triangle.frag.
layout(constant_id = 0) const uint MAX_TEXTURES = 1;
layout(constant_id = 1) const uint SAMPLER_COUNT = 1;
// The stored value for "exactly on the outline", Font::SDF_ON_EDGE.
layout(constant_id = 2) const uint SDF_ON_EDGE = 128;

layout(set = 1, binding = 0) uniform texture2D textures[MAX_TEXTURES];
layout(set = 1, binding = 1) uniform sampler samplers[SAMPLER_COUNT];

layout(location = 0) out vec4 outColor;

void main()
{
    // The atlas has one channel, so the distance is in red. The format is
    // linear (R8_UNORM): an sRGB format would bend the distances.
    float distance = texture(sampler2D(textures[nonuniformEXT(fragTextureIndex)],
                                       samplers[nonuniformEXT(fragSamplerIndex)]),
                             fragUV).r;
    float edge = float(SDF_ON_EDGE) / 255.0;

    // fwidth says how much the distance changes from one screen pixel to the
    // next. Fading over that range gives about one pixel of smooth edge at
    // any text size: sharp when large, not jagged when small.
    float halfPixel = max(fwidth(distance), 1e-5) * 0.5;
    float fill = smoothstep(edge - halfPixel, edge + halfPixel, distance);
    // The outline is the same test at a lower threshold, further out. The
    // letter is drawn on top of it, so only the band outside shows.
    float outline = 0.0;
    if (fragOutlineWidth > 0.0)
    {
        float outer = edge - fragOutlineWidth;
        outline = smoothstep(outer - halfPixel, outer + halfPixel, distance);
    }

    // Combine the letter over its outline ("over" compositing), then hand
    // the result to the normal alpha blending.
    float fillAlpha = fill * fragColor.a;
    float outlineAlpha = outline * fragOutlineColor.a * (1.0 - fillAlpha);
    float alpha = fillAlpha + outlineAlpha;
    // Pixels outside every shape write nothing, which saves blending work.
    if (alpha <= 0.0)
        discard;
    vec3 color = (fragColor.rgb * fillAlpha + fragOutlineColor.rgb * outlineAlpha) / alpha;
    outColor = vec4(color, alpha);
}
