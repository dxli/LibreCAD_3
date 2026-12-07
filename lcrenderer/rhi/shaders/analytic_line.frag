#version 440
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vPosition;
layout(location = 2) in vec2 vStart;
layout(location = 3) in vec2 vEnd;
layout(location = 4) in float vRadius;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 axis = vEnd - vStart;
    float lineLength = length(axis);
    vec2 tangent = axis / lineLength;
    vec2 delta = vPosition - vStart;
    float along = dot(delta, tangent);
    float across = abs(delta.x * -tangent.y + delta.y * tangent.x);
    vec2 q = abs(vec2(along - lineLength * 0.5, across)) - vec2(lineLength * 0.5, vRadius);
    float distanceToLine = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
    fragColor = vColor * clamp(0.5 - distanceToLine, 0.0, 1.0);
}
