// Bloom downsample (Jimenez 2014, "Next Generation Post Processing in Call of Duty: Advanced Warfare"): 13 bilinear taps.
// The first level averages its 5 groups weighted by 1 / (1 + luma), so single very bright pixels do not flicker.

uniform sampler2D uTexSource;
uniform vec2 uSourceTexel; // 1 / source size
uniform vec2 uTargetSize;
uniform bool uFirstLevel;

out vec3 fColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

vec3 karis(vec3 a, vec3 b, vec3 c, vec3 d)
{
    vec3 avg = (a + b + c + d) * 0.25;
    return avg / (1.0 + luma(avg));
}

void main()
{
    vec2 uv = gl_FragCoord.xy / uTargetSize;
    vec2 t = uSourceTexel;

    vec3 a = texture(uTexSource, uv + t * vec2(-2, 2)).rgb;
    vec3 b = texture(uTexSource, uv + t * vec2(0, 2)).rgb;
    vec3 c = texture(uTexSource, uv + t * vec2(2, 2)).rgb;
    vec3 d = texture(uTexSource, uv + t * vec2(-2, 0)).rgb;
    vec3 e = texture(uTexSource, uv).rgb;
    vec3 f = texture(uTexSource, uv + t * vec2(2, 0)).rgb;
    vec3 g = texture(uTexSource, uv + t * vec2(-2, -2)).rgb;
    vec3 h = texture(uTexSource, uv + t * vec2(0, -2)).rgb;
    vec3 i = texture(uTexSource, uv + t * vec2(2, -2)).rgb;
    vec3 j = texture(uTexSource, uv + t * vec2(-1, 1)).rgb;
    vec3 k = texture(uTexSource, uv + t * vec2(1, 1)).rgb;
    vec3 l = texture(uTexSource, uv + t * vec2(-1, -1)).rgb;
    vec3 m = texture(uTexSource, uv + t * vec2(1, -1)).rgb;

    if (uFirstLevel)
    {
        vec3 groups = karis(j, k, l, m) * 0.5;
        groups += karis(a, b, d, e) * 0.125;
        groups += karis(b, c, e, f) * 0.125;
        groups += karis(d, e, g, h) * 0.125;
        groups += karis(e, f, h, i) * 0.125;
        // undo the 1 / (1 + luma) weighting on average, so that the bloom keeps its energy
        fColor = groups / max(1.0 - luma(groups), 1e-3);
    }
    else
        fColor = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
}
