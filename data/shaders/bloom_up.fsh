// Bloom upsample: 3x3 tent filter of the smaller level, added (blending) onto the next larger level

uniform sampler2D uTexSource;
uniform vec2 uSourceTexel; // 1 / source size
uniform vec2 uTargetSize;

out vec3 fColor;

void main()
{
    vec2 uv = gl_FragCoord.xy / uTargetSize;
    vec2 t = uSourceTexel;

    vec3 sum = texture(uTexSource, uv).rgb * 4.0;
    sum += (texture(uTexSource, uv + t * vec2(-1, 0)).rgb + texture(uTexSource, uv + t * vec2(1, 0)).rgb
            + texture(uTexSource, uv + t * vec2(0, -1)).rgb + texture(uTexSource, uv + t * vec2(0, 1)).rgb)
           * 2.0;
    sum += texture(uTexSource, uv + t * vec2(-1, -1)).rgb + texture(uTexSource, uv + t * vec2(1, -1)).rgb
           + texture(uTexSource, uv + t * vec2(-1, 1)).rgb + texture(uTexSource, uv + t * vec2(1, 1)).rgb;

    fColor = sum / 16.0;
}
