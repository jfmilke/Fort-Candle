// Fire and ember particles: emissive cubes, fogged like the scene

#include "scene.glsli"

uniform float uEmissive; // brightness of a fully hot particle

in vec3 vColor;
in vec3 vWorldPos;
in float vBlend;

out vec3 fColor;

void main()
{
    // the particle colors are sRGB values
    vec3 color = pow(mix(vColor * 0.2, vColor, vBlend), vec3(2.2)) * uEmissive;

    vec3 transmittance;
    fColor = applyFog(color, vWorldPos, transmittance);
}
