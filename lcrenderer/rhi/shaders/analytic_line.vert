#version 440
layout(location = 0) in vec2 inStart;
layout(location = 1) in vec2 inEnd;
layout(location = 2) in float inRadius;
layout(location = 3) in uint inCap;
layout(location = 4) in vec4 inColor;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vStart;
layout(location = 2) out vec2 vEnd;
layout(location = 3) out float vRadius;
layout(location = 4) flat out uint vCap;
layout(binding = 0) uniform buf { mat4 mvp; } ubuf;
void main()
{
    vec2 axis = inEnd - inStart;
    float lineLength = length(axis);
    vec2 tangent = axis / lineLength;
    vec2 extent = (inRadius + 0.5) * tangent;
    vec2 normal = (inRadius + 0.5) * vec2(-tangent.y, tangent.x);
    vec2 p0 = inStart - extent - normal;
    vec2 p1 = inEnd + extent - normal;
    vec2 p2 = inEnd + extent + normal;
    vec2 p3 = inStart - extent + normal;
    int corner = gl_VertexIndex % 6;
    vec2 inPosition = corner == 0 || corner == 3 ? p0 :
                      corner == 1 ? p1 : corner == 2 || corner == 4 ? p2 : p3;
    gl_Position = ubuf.mvp * vec4(inPosition, 0.0, 1.0);
    vColor = inColor;
    vStart = inStart;
    vEnd = inEnd;
    vRadius = inRadius;
    vCap = inCap;
}
