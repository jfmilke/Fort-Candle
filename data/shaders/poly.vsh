uniform mat4 uView;
uniform mat4 uProj;

// this is an affine transform! we can omit the last row for efficiency
uniform mat4x3 uModel;

// keeps the side of the plane where dot(plane, (worldPos, 1)) >= 0 (planar reflections; only active with GL_CLIP_DISTANCE0)
uniform vec4 uClipPlane;

in vec3 aPosition;
in vec3 aNormal;
in vec3 aTangent;
in vec2 aTexCoord;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vTexCoord;

void main()
{
    // assume uModel has no non-uniform scaling
    vNormal = mat3(uModel) * aNormal;

    // y-flip to match blenders uv-mapping
    vTexCoord = aTexCoord;
    vTexCoord.y = 1.0 - aTexCoord.y;

    vWorldPos = uModel * vec4(aPosition, 1.0);
    gl_Position = uProj * uView * vec4(vWorldPos, 1);
    gl_ClipDistance[0] = dot(vec4(vWorldPos, 1.0), uClipPlane);
}
