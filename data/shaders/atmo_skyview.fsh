// Sky-view LUT (Hillaire 2020): sky radiance seen from the game world for all directions, per frame (depends on the sun)

#include "atmosphere.glsli"

uniform sampler2D uTransmittance;
uniform sampler2D uMultiScatter;
uniform vec3 uSunDir;
uniform vec2 uSize;

out vec4 fColor;

void main()
{
    float viewHeight = kGroundRadius + kViewHeight;

    float viewZenithCos, lightViewCos;
    skyViewDecode(gl_FragCoord.xy / uSize, viewHeight, viewZenithCos, lightViewCos);

    // local frame: y up, the sun in the x/y plane
    float viewZenithSin = sqrt(max(1.0 - viewZenithCos * viewZenithCos, 0.0));
    vec3 rd = vec3(viewZenithSin * lightViewCos, viewZenithCos, viewZenithSin * sqrt(max(1.0 - lightViewCos * lightViewCos, 0.0)));
    vec3 sunDir = vec3(sqrt(max(1.0 - uSunDir.y * uSunDir.y, 0.0)), uSunDir.y, 0.0);
    vec3 ro = vec3(0.0, viewHeight, 0.0);

    float tGround = raySphere(ro, rd, kGroundRadius);
    float tMax = tGround >= 0.0 ? tGround : raySphere(ro, rd, kTopRadius);

    float cosTheta = dot(rd, sunDir);
    float phaseR = rayleighPhase(cosTheta);
    float phaseM = miePhase(cosTheta);

    // quadratic step distribution: dense near the viewer, where the air is densest
    const int kSteps = 32;
    vec3 luminance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    float tPrev = 0.0;
    for (int i = 0; i < kSteps; ++i)
    {
        float f = (float(i) + 1.0) / float(kSteps);
        float t = tMax * f * f;
        float dt = t - tPrev;
        vec3 p = ro + rd * (tPrev + 0.5 * dt);
        tPrev = t;

        float pr = length(p);
        float muSun = dot(p / pr, sunDir);
        MediumSample m = sampleMedium(pr - kGroundRadius);
        vec3 extinction = max(m.extinction, vec3(1e-7));
        vec3 stepTransmittance = exp(-m.extinction * dt);

        float earthShadow = raySphere(p, sunDir, kGroundRadius) >= 0.0 ? 0.0 : 1.0;
        vec3 sunTransmittance = transmittanceToTop(uTransmittance, pr, muSun);
        vec3 S = earthShadow * sunTransmittance * (m.rayleigh * phaseR + m.mie * phaseM)
                 + multipleScattering(uMultiScatter, pr, muSun) * m.scattering;

        luminance += throughput * (S - S * stepTransmittance) / extinction;
        throughput *= stepTransmittance;
    }

    fColor = vec4(luminance, 1.0);
}
