// Half-resolution screen-space effects, from the resolved scene depth:
//  - rgb: light shafts, the radiance to add to each pixel: the sun light that the inline fog assumed but the sun shadow map blocks
//         (negative) plus the light of the point lights scattered by the fog (positive);
//  - a:   ambient occlusion (ground-truth-based, Jimenez et al. 2016, after XeGTAO), 1 = unoccluded.
// Both are jittered per pixel with interleaved gradient noise; blur.fsh smooths them.

#include "scene.glsli"
#include "shadows.glsli"

struct PointLight
{
    vec3 position;
    vec3 color;
    float intensity;
    float radius;
};

#define MAX_POINTLIGHTS 256

layout(std140) uniform PointLightUBO
{
    PointLight ubPointLights[MAX_POINTLIGHTS];
};

uniform sampler2DRect uTexDepth; // full resolution
uniform mat4 uProj;
uniform mat4 uInvProj;
uniform mat4 uInvView;

uniform bool uAO;
uniform float uAORadius;
uniform float uAOStrength;

uniform bool uShafts;
uniform int uShaftSteps;
uniform float uShaftDistance;
uniform bool uSunShafts;   // sun on (and shadowed)
uniform bool uPointShafts; // point lights on
uniform vec3 uLightColor;  // shadow-casting point light
uniform float uLightIntensity;
uniform float uLightRadius;
uniform int uPointLightCount;

out vec4 fColor;

vec2 fullSize;

vec3 viewPos(vec2 fc)
{
    float d = texture(uTexDepth, fc).x;
    vec4 p = uInvProj * vec4(fc / fullSize * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

float fastAcos(float x)
{
    float res = -0.156583 * abs(x) + M_PI * 0.5;
    res *= sqrt(1.0 - abs(x));
    return x >= 0.0 ? res : M_PI - res;
}

float ambientOcclusion(vec2 fc, vec3 P)
{
    // facet normal from the depth buffer: the neighbors on the same facet (smaller depth difference)
    vec3 Pr = viewPos(fc + vec2(1, 0)), Pl = viewPos(fc - vec2(1, 0));
    vec3 Pu = viewPos(fc + vec2(0, 1)), Pd = viewPos(fc - vec2(0, 1));
    vec3 dx = abs(Pr.z - P.z) < abs(P.z - Pl.z) ? Pr - P : P - Pl;
    vec3 dy = abs(Pu.z - P.z) < abs(P.z - Pd.z) ? Pu - P : P - Pd;
    vec3 N = normalize(cross(dx, dy));
    vec3 V = normalize(-P);

    float radiusPx = uAORadius * uProj[1][1] * 0.5 * fullSize.y / -P.z;
    if (radiusPx < 2.0)
        return 1.0;
    radiusPx = min(radiusPx, 160.0);

    const int kSlices = 3;
    const int kSteps = 6;
    float noiseSlice = interleavedGradientNoise(gl_FragCoord.xy);
    float noiseStep = interleavedGradientNoise(gl_FragCoord.xy + vec2(13.0, 7.0));
    float falloffRange = 0.6 * uAORadius;
    float falloffMul = -1.0 / falloffRange;
    float falloffAdd = (uAORadius - falloffRange) / falloffRange + 1.0;

    float visibility = 0.0;
    for (int s = 0; s < kSlices; ++s)
    {
        float phi = (float(s) + noiseSlice) * M_PI / float(kSlices);
        vec2 omega = vec2(cos(phi), sin(phi));

        vec3 directionVec = vec3(omega, 0.0);
        vec3 orthoDirectionVec = directionVec - dot(directionVec, V) * V;
        vec3 axisVec = normalize(cross(orthoDirectionVec, V));
        vec3 projectedNormal = N - axisVec * dot(N, axisVec);
        float projectedNormalLength = length(projectedNormal);
        float signNorm = sign(dot(orthoDirectionVec, projectedNormal));
        float cosNorm = saturate(dot(projectedNormal, V) / max(projectedNormalLength, 1e-4));
        float n = signNorm * fastAcos(cosNorm);

        float lowHorizonCos0 = cos(n + M_PI * 0.5);
        float lowHorizonCos1 = cos(n - M_PI * 0.5);
        float horizonCos0 = lowHorizonCos0;
        float horizonCos1 = lowHorizonCos1;

        for (int k = 0; k < kSteps; ++k)
        {
            float st = (float(k) + noiseStep) / float(kSteps);
            vec2 offset = omega * max(st * st * radiusPx, float(k) + 1.0);

            vec3 d0 = viewPos(fc + offset) - P;
            vec3 d1 = viewPos(fc - offset) - P;
            float l0 = length(d0);
            float l1 = length(d1);
            float shc0 = dot(d0 / max(l0, 1e-4), V);
            float shc1 = dot(d1 / max(l1, 1e-4), V);
            shc0 = mix(lowHorizonCos0, shc0, saturate(l0 * falloffMul + falloffAdd));
            shc1 = mix(lowHorizonCos1, shc1, saturate(l1 * falloffMul + falloffAdd));
            horizonCos0 = max(horizonCos0, shc0);
            horizonCos1 = max(horizonCos1, shc1);
        }

        projectedNormalLength = mix(projectedNormalLength, 1.0, 0.05);
        float h0 = -fastAcos(horizonCos1);
        float h1 = fastAcos(horizonCos0);
        h0 = n + clamp(h0 - n, -M_PI * 0.5, M_PI * 0.5);
        h1 = n + clamp(h1 - n, -M_PI * 0.5, M_PI * 0.5);
        float iarc0 = (cosNorm + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
        float iarc1 = (cosNorm + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
        visibility += projectedNormalLength * (iarc0 + iarc1);
    }
    visibility /= float(kSlices);
    return pow(saturate(visibility), uAOStrength);
}

float pointAttenuation(float d, float radius) { return saturate(pow2(saturate(1.0 - pow4(d / radius))) / (d * d + 1.0)); }

vec3 lightShafts(vec3 rayEnd)
{
    vec3 ro = uCamPos;
    vec3 toEnd = rayEnd - ro;
    float sceneDist = length(toEnd);
    vec3 rd = toEnd / sceneDist;

    vec3 result = vec3(0.0);

    // ray march the sun shadows and the shadow-casting point light
    float marchDist = min(sceneDist, uShaftDistance);
    float dt = marchDist / float(uShaftSteps);
    float jitter = interleavedGradientNoise(gl_FragCoord.xy);
    float cosSun = dot(rd, uSunDir);
    vec3 blockedSun = vec3(0.0);
    vec3 pointScatter = vec3(0.0);
    for (int i = 0; i < uShaftSteps; ++i)
    {
        vec3 p = ro + rd * (float(i) + jitter) * dt;
        FogSample extinction = fogExtinction(p);
        vec3 toCamera = fogTransmittance(fogOpticalDepth(ro, p)) * dt; // transmittance to the camera, times the step
        if (uSunShafts)
        {
            float blocked = 1.0 - DirShadowAt(p);
            if (blocked > 0.0)
                blockedSun += fogSunSource(extinction, cosSun) * toCamera * blocked;
        }
        if (uPointShafts)
        {
            float d = length(p - uLightPos);
            if (d < uLightRadius)
            {
                float visible = uPointShadows ? PointShadowAt(p) : 1.0;
                pointScatter += (extinction.haze + extinction.ground) * toCamera * pointAttenuation(d, uLightRadius) * visible;
            }
        }
    }
    // isotropic phase: a light of color c (irradiance pi * c) scatters c / 4
    result -= blockedSun;
    result += uFogAlbedo * uLightColor * uLightIntensity * pointScatter * 0.25;

    // the other point lights, unshadowed: closed-form integral of 1 / (d^2 + 1) along the ray inside the light radius
    if (uPointShafts)
        for (int j = 0; j < uPointLightCount; ++j)
        {
            PointLight pl = ubPointLights[j];
            vec3 toLight = pl.position - ro;
            float tc = dot(toLight, rd);
            float h2 = dot(toLight, toLight) - tc * tc;
            float r2 = pl.radius * pl.radius;
            if (h2 >= r2)
                continue;
            float s = sqrt(r2 - h2);
            float t0 = max(tc - s, 0.0);
            float t1 = min(tc + s, sceneDist);
            if (t1 <= t0)
                continue;
            float a = sqrt(h2 + 1.0);
            float integral = (atan((t1 - tc) / a) - atan((t0 - tc) / a)) / a;
            vec3 closest = ro + rd * clamp(tc, t0, t1);
            FogSample extinction = fogExtinction(closest);
            vec3 w = (extinction.haze + extinction.ground) * fogTransmittance(fogOpticalDepth(ro, closest));
            result += uFogAlbedo * pl.color * pl.intensity * integral * w * 0.25 * 0.6; // 0.6: the windowing of the falloff
        }

    return result;
}

void main()
{
    fullSize = vec2(textureSize(uTexDepth));

    // this half-resolution pixel stands for the full-resolution pixel at its lower left
    vec2 fc = gl_FragCoord.xy * 2.0 - 0.5;
    float depth = texture(uTexDepth, fc).x;

    vec4 result = vec4(0.0, 0.0, 0.0, 1.0);
    vec3 P = viewPos(fc);

    if (uAO && depth < 1.0)
        result.a = ambientOcclusion(fc, P);

    if (uShafts && uFogEnabled)
    {
        vec3 world = (uInvView * vec4(P, 1.0)).xyz;
        if (depth >= 1.0) // sky
            world = uCamPos + normalize(world - uCamPos) * uFogMaxDistance;
        result.rgb = lightShafts(world);
    }

    fColor = result;
}
