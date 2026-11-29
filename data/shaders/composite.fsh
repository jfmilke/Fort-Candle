// Applies the half-resolution effects to the resolved HDR scene: ambient occlusion darkens the sky light only,
// light shafts add (or, in sun shadows, remove) the fog's in-scattering. Upsampled depth-aware.

uniform sampler2DRect uTexColor;
uniform sampler2DRect uTexAmbient;
uniform sampler2DRect uTexDepth;
uniform sampler2DRect uTexEffects; // half resolution: rgb light shafts, a ambient occlusion
uniform vec2 uDepthParams;
uniform bool uAO;
uniform bool uShafts;
uniform int uDebugView; // 1: ambient occlusion, 2: light shafts, 3: sky light

out vec3 fColor;

float linearDepthAt(vec2 fullResCoord)
{
    float d = texture(uTexDepth, fullResCoord).x;
    return uDepthParams.x / (d * 2.0 - 1.0 + uDepthParams.y);
}

void main()
{
    vec2 fc = gl_FragCoord.xy;
    vec3 color = texture(uTexColor, fc).rgb;

    if (uAO || uShafts)
    {
        // joint bilateral upsampling: the 2x2 nearest half-resolution texels, weighted by position and depth similarity
        float z = linearDepthAt(fc);
        vec2 h = fc * 0.5;
        vec2 base = floor(h - 0.5) + 0.5;
        vec2 f = h - base;

        vec4 sum = vec4(0.0);
        float weightSum = 0.0;
        for (int y = 0; y <= 1; ++y)
            for (int x = 0; x <= 1; ++x)
            {
                vec2 t = base + vec2(x, y);
                float bilinear = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
                float zt = linearDepthAt(t * 2.0 - 0.5);
                float w = (bilinear + 1e-3) * exp(-abs(zt - z) / (0.02 * z + 0.02));
                sum += texture(uTexEffects, t) * w;
                weightSum += w;
            }
        vec4 effects = sum / max(weightSum, 1e-5);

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
