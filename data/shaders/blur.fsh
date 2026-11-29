// Depth-aware (bilateral) separable blur of the half-resolution effects (light shafts, ambient occlusion)

uniform sampler2DRect uTexInput; // half resolution
uniform sampler2DRect uTexDepth; // full resolution
uniform vec2 uDirection;         // (1, 0) or (0, 1)
uniform vec2 uDepthParams;       // (proj[3][2], proj[2][2]): linear depth = x / (ndc z + y)

out vec4 fColor;

float linearDepth(vec2 halfResCoord)
{
    float d = texture(uTexDepth, halfResCoord * 2.0 - 0.5).x;
    return uDepthParams.x / (d * 2.0 - 1.0 + uDepthParams.y);
}

void main()
{
    const float kWeights[5] = float[](0.2270, 0.1945, 0.1216, 0.0540, 0.0162);

    vec2 c = gl_FragCoord.xy;
    float z0 = linearDepth(c);

    vec4 sum = texture(uTexInput, c) * kWeights[0];
    float weightSum = kWeights[0];
    for (int i = 1; i < 5; ++i)
        for (int side = -1; side <= 1; side += 2)
        {
            vec2 p = c + uDirection * float(i * side);
            float w = kWeights[i] * exp(-abs(linearDepth(p) - z0) / (0.03 * z0 + 0.05));
            sum += texture(uTexInput, p) * w;
            weightSum += w;
        }

    fColor = sum / weightSum;
}
