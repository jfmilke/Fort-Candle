// Transmittance LUT: transmittance from a height towards the top of the atmosphere, for every zenith angle (computed once)

#include "atmosphere.glsli"

uniform vec2 uSize;

out vec4 fColor;

void main()
{
    float r, mu;
    transmittanceRMu(gl_FragCoord.xy / uSize, r, mu);

    vec3 ro = vec3(0.0, r, 0.0);
    vec3 rd = vec3(sqrt(max(1.0 - mu * mu, 0.0)), mu, 0.0);
    float tMax = raySphere(ro, rd, kTopRadius);

    const int kSteps = 40;
    float dt = max(tMax, 0.0) / float(kSteps);
    vec3 opticalDepth = vec3(0.0);
    for (int i = 0; i < kSteps; ++i)
    {
        vec3 p = ro + rd * (float(i) + 0.5) * dt;
        opticalDepth += sampleMedium(length(p) - kGroundRadius).extinction * dt;
    }

    fColor = vec4(exp(-opticalDepth), 1.0);
}
