// Scene shader for all instances: flat-shaded low-poly meshes colored from the palette texture.
//
// Light: the sun (with shadows, through thin foliage), the sky (irradiance from the atmosphere, by facet orientation),
// the point lights (the camp fire with cube map shadows), and the height fog in front of the surface.
// fAmbient receives the (fogged) sky light separately, so that the ambient occlusion can darken it alone.

#include "brdf.glsli"
#include "scene.glsli"
#include "shadows.glsli"

struct DirectionalLight
{
    vec3 direction;
    vec3 color;
};

struct PointLight
{
    vec3 position;
    vec3 color;
    float intensity;
    float radius;
};

#define MAX_POINTLIGHTS 256

layout(std140) uniform PointLightUBO // Pointlights
{
    PointLight ubPointLights[MAX_POINTLIGHTS];
};

// Textures
uniform sampler2D uTexAlbedo;

// Light
uniform bool uEnableAmbientL;
uniform bool uEnableDirectionalL;
uniform bool uEnablePointL;
uniform vec3 uLightColor; // shadow-casting point light (position in shadows.glsli)
uniform float uLightIntensity;
uniform float uLightRadius;
uniform int uPointLightCount; // valid entries of ubPointLights

// Instance
uniform uint uPickingID;
uniform uint uAlbedoBiasPacked;
uniform float uRoughness;
uniform float uTranslucency;

// Render Parameters
uniform bool uRenderNormals;
uniform bool uFogOfWar;

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vTexCoord;

out vec3 fColor;
out vec3 fAmbient;
out uint fPickID;

vec4 unpackSaturatedFloat4(uint value)
{
    vec4 res;
    res.w = float((value >> 0) & 0xFF) / 255.f;
    res.z = float((value >> 8) & 0xFF) / 255.f;
    res.y = float((value >> 16) & 0xFF) / 255.f;
    res.x = float((value >> 24) & 0xFF) / 255.f;
    return res;
}

float getInverseSquareFalloffAttenuation(float lightDistance, float lightRadius)
{
    const float res = pow2(saturate(1 - pow4(lightDistance / lightRadius))) / (pow2(lightDistance) + 1.0);
    return saturate(res);
}

// Sunlight passing through a thin surface towards the viewer (Barré-Brisebois & Bouchard 2011), strongest when backlit
vec3 translucentLight(vec3 N, vec3 V, vec3 L, vec3 albedo, vec3 lightColor)
{
    vec3 H = normalize(L + N * 0.3);
    float forward = pow(saturate(dot(V, -H)), 4.0) * 1.5;
    float wrap = saturate(-dot(N, L)) * 0.4; // the far side glows a little from any angle
    return albedo * lightColor * (forward + wrap) * uTranslucency;
}

void main()
{
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing)
        N = -N;

    if (uRenderNormals)
    {
        fColor = saturate(N);
        fAmbient = vec3(0.0);
        fPickID = uPickingID;
        return;
    }

    float roughness = clamp(uRoughness, 0.025, 1.0);
    float metalness = 0.0;

    // read color texture and apply bias
    vec3 albedo = texture(uTexAlbedo, vTexCoord).rgb;
    vec4 albedoBias = unpackSaturatedFloat4(uAlbedoBiasPacked);
    // NOTE: while albedo is automatically converted to linear because we loaded it as an sRGB texture,
    // we have to do it manually for our color bias here
    albedo = saturate(lerp(albedo, pow(albedoBias.rgb, vec3(2.2)), albedoBias.a));

    float dotNV = saturate(dot(N, V));
    vec3 F0 = lerp(vec3(M_F_DIELECTRIC), albedo, metalness);

    // sky light: the irradiance for this facet's orientation (blue from above, warm towards the sun, ground-tinted from below)
    vec3 ambient = vec3(0.0);
    if (uEnableAmbientL)
        ambient = calculateIndirectDiffuseLight(skyIrradiance(N), F0, dotNV, N, V, metalness, 1.0, albedo);

    vec3 direct = vec3(0.0);

    // sun
    if (uEnableDirectionalL)
    {
        vec3 L = uSunDir;
        vec3 sunColor = sunLightColor();
        float shadow = uDirShadows ? DirShadow(vWorldPos, N, L) : 1.0;
        direct += calculateDirectLight(L, V, dotNV, sunColor, N, F0, 1.0, roughness, metalness, albedo) * shadow;
        if (uTranslucency > 0.0)
            direct += translucentLight(N, V, L, albedo, sunColor) * max(shadow, 0.4); // the canopy shades itself only partly
    }

    if (uEnablePointL)
    {
        // shadow-casting point light (the camp fire)
        vec3 PL = normalize(uLightPos - vWorldPos);
        float Ldistance = length(uLightPos - vWorldPos);
        vec3 Lradiance = uLightColor * uLightIntensity * getInverseSquareFalloffAttenuation(Ldistance, uLightRadius);
        if (any(Lradiance))
        {
            float shadow = uPointShadows ? PointShadow(vWorldPos, uCamPos) : 1.0;
            direct += calculateDirectLight(PL, V, dotNV, Lradiance, N, F0, 1.0, roughness, metalness, albedo) * shadow;
        }

        // instance lights
        for (int i = 0; i < uPointLightCount; i++)
        {
            PointLight pl = ubPointLights[i];
            float PLdistance = length(pl.position - vWorldPos);
            if (PLdistance >= pl.radius)
                continue;
            vec3 PLradiance = pl.color * pl.intensity * getInverseSquareFalloffAttenuation(PLdistance, pl.radius);
            direct += calculateDirectLight(normalize(pl.position - vWorldPos), V, dotNV, PLradiance, N, F0, 1.0, roughness, metalness, albedo);
        }
    }

    vec3 transmittance;
    vec3 color = applyFog(max(ambient + direct, vec3(0.0)), vWorldPos, transmittance);
    ambient *= transmittance;

    if (uFogOfWar)
    {
        const float viewDist = 25.0;
        float visible = saturate(1.0 - exp((length(uCamPos.xz - vWorldPos.xz) - viewDist) * 0.3));
        color *= visible;
        ambient *= visible;
    }

    fColor = color;
    fAmbient = ambient;
    fPickID = uPickingID;
}
