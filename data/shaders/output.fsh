// Final image: bloom, exposure, tone mapping (AgX or ACES), grading, then the gameplay effects
// (desaturation and vignette when the fire runs low), sepia and dithering

uniform sampler2D uTexColor; // composited HDR scene
uniform sampler2D uTexBloom; // largest bloom level (half resolution)
uniform sampler2DRect uTexDepth;

uniform bool uEnableBloom;
uniform float uBloomStrength;
uniform float uBloomLevels;
uniform float uExposure;
uniform bool uEnableTonemap;
uniform int uTonemapper;
uniform float uSaturation;
uniform float uContrast;
uniform bool uEnableGamma;
uniform bool uShowPostProcess;
uniform bool uEnableSepia;
uniform bool uEnableVignette;
uniform bool uEnableDesaturate;
uniform float uDesaturationStrength;
uniform float uSepiaStrength;
uniform vec3 uVignetteColor;
uniform float uVignetteStrength;
uniform float uVignetteSoftness;
uniform float uVignetteRadius;

out vec3 fColor;

const vec3 SEPIA = vec3(1.2, 1.0, 0.8);
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

// AgX (Troy Sobotka), polynomial fit by Benjamin Wrensch; returns display-encoded (sRGB-like) values
vec3 agxContrast(vec3 x)
{
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

vec3 agx(vec3 color, bool punchy)
{
    const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, //
                            0.0784335999999992, 0.878468636469772, 0.0784336,           //
                            0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, //
                             -0.0980208811401368, 1.15190312990417, -0.0980434501171241, //
                             -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393;
    const float maxEv = 4.026069;

    color = inset * max(color, vec3(1e-10));
    color = clamp(log2(color), minEv, maxEv);
    color = (color - minEv) / (maxEv - minEv);
    color = agxContrast(color);

    if (punchy)
    {
        float luma = dot(color, LUMA);
        color = pow(max(color, vec3(0.0)), vec3(1.25));
        color = luma + 1.3 * (color - luma);
    }

    return clamp(outset * color, 0.0, 1.0);
}

// accurate linear to sRGB conversion
vec3 applySRGBCurve(vec3 x)
{
    x = clamp(x, 0.0, 1.0);
    return mix(vec3(1.055) * pow(x, vec3(1.0 / 2.4)) - vec3(0.055), x * vec3(12.92), lessThan(x, vec3(0.0031308)));
}

// ACES filmic fit (Narkowicz 2015)
vec3 aces(vec3 x)
{
    x *= 0.6;
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 vignette(vec3 color, vec3 vignetteColor, float radius, float softness, vec2 size, float alpha)
{
    vec2 cDist = gl_FragCoord.xy / size - vec2(0.5); // Distance to center
    float vignette = smoothstep(radius, radius - softness, length(cDist));
    return mix(color, color * vignette + (1.0 - vignette) * vignetteColor, alpha);
}

float interleavedGradientNoise(vec2 pixel) { return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715)))); }

void main()
{
    vec2 size = vec2(textureSize(uTexColor, 0));
    vec2 uv = gl_FragCoord.xy / size;

    vec3 color = texture(uTexColor, uv).rgb;
    if (uEnableBloom)
        color = mix(color, texture(uTexBloom, uv).rgb / uBloomLevels, uBloomStrength);

    color *= exp2(uExposure);

    if (uEnableTonemap)
    {
        if (uTonemapper == 2)
            color = applySRGBCurve(aces(color));
        else
            color = agx(color, uTonemapper == 1);
    }
    else if (uEnableGamma)
        color = applySRGBCurve(color);

    // grading in display space
    color = (color - 0.5) * uContrast + 0.5;
    color = mix(vec3(dot(color, LUMA)), color, uSaturation);
    color = clamp(color, 0.0, 1.0);

    // debug effect: invert the foreground (uShowPostProcess is never enabled by the game)
    if (uShowPostProcess && texture(uTexDepth, gl_FragCoord.xy).x < 1.0)
        color = 1.0 - color;

    if (uEnableDesaturate)
        color = mix(color, vec3(dot(color, LUMA)), uDesaturationStrength);

    if (uEnableSepia)
        color = mix(color, vec3(dot(color, LUMA)) * SEPIA, uSepiaStrength);

    if (uEnableVignette)
        color = vignette(color, uVignetteColor, uVignetteRadius, uVignetteSoftness, size, uVignetteStrength);

    // dither against banding in the sky gradients
    color += (interleavedGradientNoise(gl_FragCoord.xy) - 0.5) / 255.0;

    fColor = color;
}
