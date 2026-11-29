// Water surface: a flat grid (world positions) displaced by a few traveling waves; the fragment shader shades each triangle flat

uniform mat4 uView;
uniform mat4 uProj;
uniform float uRuntime;
uniform float uWaveHeight;

in vec3 aPosition;

out vec3 vWorldPos;

float waves(vec2 p, float t)
{
    float h = sin(dot(p, vec2(0.80, 0.60)) * 0.55 + t * 1.1);
    h += 0.7 * sin(dot(p, vec2(-0.50, 0.86)) * 0.85 + t * 1.6);
    h += 0.45 * sin(dot(p, vec2(0.95, -0.31)) * 1.35 + t * 2.2);
    h += 0.3 * sin(dot(p, vec2(-0.20, -0.98)) * 2.1 + t * 2.9);
    h += 0.25 * sin(dot(p, vec2(0.62, -0.78)) * 3.1 + t * 3.7);
    return h / 2.7;
}

void main()
{
    vec3 p = aPosition;
    p.y += uWaveHeight * waves(p.xz, uRuntime);
    vWorldPos = p;
    gl_Position = uProj * uView * vec4(p, 1.0);
}
