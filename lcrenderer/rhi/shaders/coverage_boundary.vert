#version 440
layout(location = 0) in uint inKind;
layout(location = 1) in vec2 inA;
layout(location = 2) in vec2 inB;
layout(location = 3) in vec2 inN0;
layout(location = 4) in vec2 inN1;
layout(location = 5) in vec2 inT0;
layout(location = 6) in vec2 inT1;
layout(location = 7) in vec4 inColor;
layout(location = 8) in vec4 inColorDx;
layout(location = 9) in vec4 inColorDy;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vA;
layout(location = 2) out vec2 vB;
layout(location = 3) out vec2 vN0;
layout(location = 4) out vec2 vN1;
layout(location = 5) out vec2 vT0;
layout(location = 6) out vec2 vT1;
layout(location = 7) flat out uint vKind;
layout(location = 8) out vec4 vColorDx;
layout(location = 9) out vec4 vColorDy;
layout(binding = 0) uniform buf { mat4 mvp; } ubuf;
void main()
{
    int corner = gl_VertexIndex % 6;
    vec2 p;
    if (inKind == 0u) {
        vec2 outerA = inA + inN0 * 0.5;
        vec2 outerB = inB + inN0 * 0.5;
        vec2 innerA = inA - inN0 * 0.5;
        vec2 innerB = inB - inN0 * 0.5;
        p = corner == 0 || corner == 3 ? innerA :
            corner == 1 ? innerB : corner == 2 || corner == 4 ? outerB : outerA;
    } else {
        vec2 offset = corner == 0 ? vec2(-0.5, -0.5) :
                      corner == 1 ? vec2( 0.5, -0.5) :
                      corner == 2 || corner == 4 ? vec2(0.5, 0.5) : vec2(-0.5, 0.5);
        p = inA + offset;
    }
    gl_Position = ubuf.mvp * vec4(p, 0.0, 1.0);
    vColor = inColor; vA = inA; vB = inB;
    vN0 = inN0; vN1 = inN1; vT0 = inT0; vT1 = inT1; vKind = inKind;
    vColorDx = inColorDx; vColorDy = inColorDy;
}
