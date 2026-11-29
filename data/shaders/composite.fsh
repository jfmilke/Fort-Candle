// Applies the half-resolution effects to the resolved HDR scene: ambient occlusion darkens the sky light only,
// light shafts add (or, in sun shadows, remove) the fog's in-scattering. Upsampled depth-aware, for each MSAA sample.

uniform sampler2DRect uTexColor;
uniform sampler2DRect uTexAmbient;
uniform sampler2DRect uTexDepth;       // resolved: one sample per pixel, the depth that the effects were computed with
uniform sampler2DMS uTexDepthSamples;  // all samples
uniform sampler2DRect uTexEffects;     // half resolution: rgb light shafts, a ambient occlusion
uniform vec2 uDepthParams;
uniform bool uAO;
uniform bool uShafts;
uniform int uDebugView; // 1: ambient occlusion, 2: light shafts, 3: sky light

out vec3 fColor;

float linearDepth(float d) { return uDepthParams.x / (d * 2.0 - 1.0 + uDepthParams.y); }

void main()
{
    vec2 fc = gl_FragCoord.xy;
    vec3 color = texture(uTexColor, fc).rgb;

    if (uAO || uShafts)
    {
        // joint bilateral upsampling: the 2x2 nearest half-resolution texels, weighted by position and depth similarity
        vec2 h = fc * 0.5;
        vec2 base = floor(h - 0.5) + 0.5;
        vec2 f = h - base;
        vec2 maxTexel = vec2(textureSize(uTexEffects)) - 0.5;

        vec4 texelEffects[4];
        float texelDepth[4];
        float texelWeight[4];
        for (int i = 0; i < 4; ++i)
        {
            vec2 offset = vec2(i & 1, i >> 1);
            // clamped here: at the image border, clamping each lookup on its own would pair one texel's depth with another's effects
            vec2 t = clamp(base + offset, vec2(0.5), maxTexel);
            vec2 bilinear = mix(1.0 - f, f, offset);
            texelEffects[i] = texture(uTexEffects, t);
            texelDepth[i] = linearDepth(texture(uTexDepth, t * 2.0 - 0.5).x);
            texelWeight[i] = bilinear.x * bilinear.y + 1e-3;
        }

        // The scene color is the average of the samples, so the effects must be as well. At an edge in front of sunlit fog, the depth
        // of a single sample in the fog would otherwise subtract all of the fog's blocked sunlight from a pixel that is only partly fog.
        int sampleCount = textureSamples(uTexDepthSamples);
        vec4 effects = vec4(0.0);
        for (int s = 0; s < sampleCount; ++s)
        {
            float z = linearDepth(texelFetch(uTexDepthSamples, ivec2(fc), s).x);
            vec4 sum = vec4(0.0);
            float weightSum = 0.0;
            for (int i = 0; i < 4; ++i)
            {
                float w = texelWeight[i] * exp(-abs(texelDepth[i] - z) / (0.02 * z + 0.02));
                sum += texelEffects[i] * w;
                weightSum += w;
            }
            // no texel at a similar depth (the weights vanish): no light shafts, unoccluded
            effects += weightSum > 1e-5 ? sum / weightSum : vec4(0.0, 0.0, 0.0, 1.0);
        }
        effects /= float(sampleCount);

        if (uAO)
            color -= texture(uTexAmbient, fc).rgb * (1.0 - effects.a);
        if (uShafts)
            color += effects.rgb;

        if (uDebugView == 1)
            color = vec3(effects.a * 0.18);
        else if (uDebugView == 2)
            color = vec3(0.18) + effects.rgb;
    }
    if (uDebugView == 3)
        color = texture(uTexAmbient, fc).rgb;

    fColor = max(color, vec3(0.0));
}
