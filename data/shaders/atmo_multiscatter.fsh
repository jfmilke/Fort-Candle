// Multiple scattering LUT (Hillaire 2020): radiance from all higher scattering orders, assuming they are isotropic,
// per height and sun zenith angle (computed once)

#include "atmosphere.glsli"

uniform sampler2D uTransmittance;
uniform vec2 uSize;

out vec4 fColor;

void main()
{
    vec2 uv = gl_FragCoord.xy / uSize;
    float cosSun = uv.x * 2.0 - 1.0;
    float r = kGroundRadius + max(uv.y * (kTopRadius - kGroundRadius), 0.01);

    vec3 ro = vec3(0.0, r, 0.0);
    vec3 sunDir = vec3(sqrt(max(1.0 - cosSun * cosSun, 0.0)), cosSun, 0.0);

    const int kSqrtDirections = 8;
    const int kSteps = 20;
    const float kIsotropicPhase = 1.0 / (4.0 * M_PI);

    vec3 luminance = vec3(0.0);   // second order scattering (per unit illuminance)
    vec3 transferred = vec3(0.0); // fraction of light scattered again (f_ms)

    for (int i = 0; i < kSqrtDirections; ++i)
        for (int j = 0; j < kSqrtDirections; ++j)
        {
            // uniform directions on the sphere
            float theta = 2.0 * M_PI * (float(i) + 0.5) / float(kSqrtDirections);
            float phi = acos(1.0 - 2.0 * (float(j) + 0.5) / float(kSqrtDirections));
            vec3 rd = vec3(sin(phi) * cos(theta), cos(phi), sin(phi) * sin(theta));

            float tGround = raySphere(ro, rd, kGroundRadius);
            float tMax = tGround >= 0.0 ? tGround : raySphere(ro, rd, kTopRadius);
            float dt = max(tMax, 0.0) / float(kSteps);

            vec3 throughput = vec3(1.0);
            for (int s = 0; s < kSteps; ++s)
            {
                vec3 p = ro + rd * (float(s) + 0.3) * dt;
                float pr = length(p);
                float muSun = dot(p / pr, sunDir);

                MediumSample m = sampleMedium(pr - kGroundRadius);
                vec3 extinction = max(m.extinction, vec3(1e-7));
                vec3 stepTransmittance = exp(-m.extinction * dt);

                float earthShadow = raySphere(p, sunDir, kGroundRadius) >= 0.0 ? 0.0 : 1.0;
                vec3 S = earthShadow * transmittanceToTop(uTransmittance, pr, muSun) * m.scattering * kIsotropicPhase;

                // integrate the source analytically over the step (energy conserving)
                luminance += throughput * (S - S * stepTransmittance) / extinction;
                transferred += throughput * (m.scattering - m.scattering * stepTransmittance) / extinction;
                throughput *= stepTransmittance;
            }

            // light bounced off the ground
            if (tGround >= 0.0)
            {
                vec3 p = ro + rd * tGround;
                float pr = length(p);
                float muSun = dot(p / pr, sunDir);
                luminance += throughput * transmittanceToTop(uTransmittance, pr, muSun) * max(muSun, 0.0) * kGroundAlbedo / M_PI;
            }
        }

    float n = float(kSqrtDirections * kSqrtDirections);
    luminance /= n;
    transferred /= n;

    // geometric series of all scattering orders
    fColor = vec4(luminance / (1.0 - transferred), 1.0);
}
