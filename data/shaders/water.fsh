// Water: flat-shaded facets that reflect the scene (planar reflection), refract the river bed, absorb light with depth
// (clear in the shallows, deep teal further out), sparkle in the sun and foam along the shore.
//
// The opaque scene behind the water (uTexSceneColor) and the reflection are already fogged along their whole light path,
// so only the water's own light (scattering, highlights, foam) is fogged here.

#include "brdf.glsli"
#include "scene.glsli"
#include "shadows.glsli"
#include "atmosphere.glsli"

uniform sampler2DRect uTexSceneColor; // resolved opaque scene
uniform sampler2DRect uTexSceneDepth; // its depth
uniform sampler2D uTexReflection;     // scene seen from the mirrored camera (half resolution)
uniform bool uReflections;
uniform sampler2D uSkyView;
uniform vec3 uSunIlluminance;

uniform mat4 uInvProj;
uniform mat4 uInvView;

uniform vec3 uWaterAbsorption;
uniform vec3 uWaterScatter;
uniform float uFoamWidth;
uniform float uRuntime;
uniform uint uPickingID;
uniform bool uEnableDirectionalL;

in vec3 vWorldPos;

out vec3 fColor;
out vec3 fAmbient;
out uint fPickID;

vec3 worldFromDepth(vec2 fragCoord, vec2 size, float depth)
{
    vec4 p = uInvProj * vec4(fragCoord / size * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    p /= p.w;
    return (uInvView * p).xyz;
}

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

void main()
{
    // facet normal of the displaced triangle
    vec3 N = normalize(cross(dFdx(vWorldPos), dFdy(vWorldPos)));
    if (N.y < 0.0)
        N = -N;

    vec3 V = normalize(uCamPos - vWorldPos);
    float NdotV = max(dot(N, V), 1e-3);
    float viewDist = length(uCamPos - vWorldPos);

    vec2 size = vec2(textureSize(uTexSceneDepth));
    vec2 fc = gl_FragCoord.xy;

    // what lies straight below this pixel: water depth for the foam
    vec3 floorStraight = worldFromDepth(fc, size, texture(uTexSceneDepth, fc).x);
    float waterDepth = max(vWorldPos.y - floorStraight.y, 0.0);

    // refraction: shift the lookup by the facet's tilt (less in the distance and in the shallows)
    vec2 shift = N.xz * vec2(1.0, -1.0) * (180.0 / max(viewDist, 2.0)) * saturate(waterDepth * 2.0);
    vec2 rc = clamp(fc + shift, vec2(0.5), size - 0.5);
    vec3 floorPos = worldFromDepth(rc, size, texture(uTexSceneDepth, rc).x);
    if (dot(floorPos - vWorldPos, V) > 0.0) // the shifted lookup hit something in front of the water: don't shift
    {
        rc = fc;
        floorPos = floorStraight;
    }
    float thickness = min(length(floorPos - vWorldPos), 50.0);
    vec3 absorb = exp(-uWaterAbsorption * thickness);

    vec3 sunColor = uEnableDirectionalL ? sunLightColor() : vec3(0.0);
    vec3 sunIlluminance = sunColor * M_PI;
    float shadow = uDirShadows ? DirShadow(vWorldPos, N, uSunDir) : 1.0;

    // light scattered inside the water body towards the viewer
    vec3 scatterColor = uWaterScatter * (skyIrradiance(vec3(0.0, 1.0, 0.0)) + sunIlluminance * max(uSunDir.y, 0.0) * mix(0.3, 1.0, shadow)) / M_PI;
    vec3 refracted = texture(uTexSceneColor, rc).rgb;

    // reflection: the mirrored scene, shifted by the facet tilt; fall back to the sky
    vec3 reflected;
    if (uReflections)
    {
        vec2 ruv = fc / size + N.xz * vec2(1.0, -1.0) * (10.0 / max(viewDist, 2.0));
        reflected = texture(uTexReflection, clamp(ruv, vec2(0.001), vec2(0.999))).rgb;
    }
    else
        reflected = skyRadiance(uSkyView, reflect(-V, N), uSunDir) * uSunIlluminance;

    float F = 0.02 + 0.98 * pow5(1.0 - NdotV);

    // sun glints on the facets
    vec3 H = normalize(uSunDir + V);
    float NdotL = saturate(dot(N, uSunDir));
    float roughness = 0.12;
    float D = ndfGGX(saturate(dot(N, H)), roughness);
    float G = gaSchlickGGX(NdotL, NdotV, roughness);
    vec3 specular = fresnelSchlick(vec3(0.02), saturate(dot(H, V))) * D * G / max(4.0 * NdotV, 1e-3) * sunColor * shadow;

    // foam: bands along the shore that drift outwards, broken up per facet
    float band = fract(waterDepth / uFoamWidth * 1.5 - uRuntime * 0.25);
    float facetNoise = hash(floor(vWorldPos.xz * 1.5));
    float shore = 1.0 - smoothstep(0.0, uFoamWidth, waterDepth);
    float foam = shore * step(0.55 + 0.35 * facetNoise, (1.0 - band) * shore + 0.2);
    foam = max(foam, 1.0 - smoothstep(uFoamWidth * 0.05, uFoamWidth * 0.15, waterDepth)); // a thin rim at the very edge
    vec3 foamColor = vec3(0.85) * (sunIlluminance * NdotL * shadow + skyIrradiance(N)) / M_PI;

    // combine: the already fogged parts (refraction, reflection) and the water's own light, which is fogged here
    vec3 T;
    vec3 inscatter;
    fogTerms(vWorldPos, T, inscatter);

    float reflectedWeight = uReflections ? F : 0.0;
    vec3 prefogged = (1.0 - foam) * ((1.0 - F) * refracted * absorb + reflectedWeight * reflected);
    vec3 prefoggedWeight = (1.0 - foam) * ((1.0 - F) * absorb + reflectedWeight);
    vec3 own = (1.0 - foam) * ((1.0 - F) * scatterColor * (1.0 - absorb) + (uReflections ? vec3(0.0) : F * reflected) + specular) + foam * foamColor;

    fColor = prefogged + own * T + inscatter * (1.0 - prefoggedWeight);
    fAmbient = vec3(0.0);
    fPickID = uPickingID;
}
