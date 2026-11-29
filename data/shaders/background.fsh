// Sky: the sky-view LUT plus the sun disc, with the horizon haze of the height fog

#include "atmosphere.glsli"
#include "scene.glsli"

uniform sampler2D uSkyView;
uniform sampler2D uTransmittance;
uniform mat4 uInvProj;
uniform mat4 uInvView;
uniform vec3 uSunIlluminance;
uniform float uSunDiscCos;      // cos of the angular radius of the sun disc
uniform float uSunDiscRadiance; // disc radiance per unit of sun illuminance

in vec2 vPosition;

out vec3 fColor;
out vec3 fAmbient; // the sky has no ambient light to occlude
out uint fPickID;  // and cannot be picked

void main()
{
    vec4 viewDir = uInvProj * vec4(vPosition * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize((uInvView * vec4(viewDir.xyz / viewDir.w, 0.0)).xyz);

    // beyond the edge of the map, below the horizon: continue the horizon instead of looking into the ground haze
    dir.y = max(dir.y, 0.0);
    dir = normalize(dir);

    vec3 L = skyRadiance(uSkyView, dir, uSunDir) * uSunIlluminance;

    // sun disc with limb darkening, behind the atmosphere
    float cosSun = dot(dir, uSunDir);
    if (cosSun > uSunDiscCos && dir.y > -0.01)
    {
        float r2 = clamp((1.0 - cosSun) / (1.0 - uSunDiscCos), 0.0, 1.0); // squared relative radius
        float mu = sqrt(1.0 - r2);
        vec3 limb = pow(vec3(mu), vec3(0.4, 0.5, 0.6));
        float edge = smoothstep(1.0, 0.85, r2); // antialiased rim
        vec3 transmittance = transmittanceToTop(uTransmittance, kGroundRadius + kViewHeight, dir.y);
        L += uSunIlluminance * uSunDiscRadiance * transmittance * limb * edge;
    }

    vec3 T;
    fColor = applyFog(L, uCamPos + dir * uFogMaxDistance, T);
    fAmbient = vec3(0.0);
    fPickID = uint(-1);
}
