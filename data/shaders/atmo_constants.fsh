// Atmosphere constants for the scene (8 x 1 texels, per frame):
//  0-3: sky light as L1 spherical harmonics of the radiance over the whole sphere (upper half: sky-view LUT, lower half: lit ground)
//  4:   sun light color at the ground (irradiance / pi, after the atmosphere's transmittance)
//  5:   average radiance over the sphere (isotropic in-scattering of the fog)

#include "atmosphere.glsli"

uniform sampler2D uTransmittance;
uniform sampler2D uSkyView;
uniform vec3 uSunDir;
uniform vec3 uSunIlluminance;

out vec4 fColor;

void main()
{
    int texel = int(gl_FragCoord.x);
    float viewHeight = kGroundRadius + kViewHeight;

    // the sun disc sets behind the horizon smoothly instead of switching off
    float sunVisible = smoothstep(-0.01, 0.01, uSunDir.y);
    vec3 sunIlluminance = uSunIlluminance * transmittanceToTop(uTransmittance, viewHeight, uSunDir.y) * sunVisible;

    if (texel == 4)
    {
        fColor = vec4(sunIlluminance / M_PI, 1.0);
        return;
    }

    // project the upper hemisphere onto L1 spherical harmonics
    const int kAzimuthSteps = 32;
    const int kZenithSteps = 16;
    const float dTheta = 0.5 * M_PI / float(kZenithSteps);
    const float dPhi = 2.0 * M_PI / float(kAzimuthSteps);

    vec3 c0 = vec3(0.0), c1 = vec3(0.0), c2 = vec3(0.0), c3 = vec3(0.0);
    vec3 irradianceUp = vec3(0.0);
    for (int i = 0; i < kZenithSteps; ++i)
    {
        float theta = (float(i) + 0.5) * dTheta;
        float dOmega = sin(theta) * dTheta * dPhi;
        for (int j = 0; j < kAzimuthSteps; ++j)
        {
            float phi = (float(j) + 0.5) * dPhi;
            vec3 dir = vec3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi));
            vec3 L = skyRadiance(uSkyView, dir, uSunDir) * uSunIlluminance * dOmega;
            c0 += L * 0.282095;
            c1 += L * 0.488603 * dir.x;
            c2 += L * 0.488603 * dir.y;
            c3 += L * 0.488603 * dir.z;
            irradianceUp += L * dir.y;
        }
    }

    // lower hemisphere: the ground, a Lambert surface lit by the sun and the sky (constant radiance)
    vec3 groundRadiance = kGroundAlbedo * (sunIlluminance * max(uSunDir.y, 0.0) + irradianceUp) / M_PI;
    c0 += groundRadiance * 0.282095 * 2.0 * M_PI;
    c2 += groundRadiance * 0.488603 * -M_PI;

    vec3 result = vec3(0.0);
    if (texel == 0)
        result = c0;
    else if (texel == 1)
        result = c1;
    else if (texel == 2)
        result = c2;
    else if (texel == 3)
        result = c3;
    else if (texel == 5)
        result = c0 * 0.282095; // average radiance: c0 * Y00
    fColor = vec4(result, 1.0);
}
