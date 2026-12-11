#version 440
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vStart;
layout(location = 2) in vec2 vEnd;
layout(location = 3) in float vRadius;
layout(location = 4) flat in uint vCap;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 axis = vEnd - vStart;
    float lineLength = length(axis);
    vec2 tangent = axis / lineLength;
    vec2 delta = gl_FragCoord.xy - vStart;
    float along = dot(delta, tangent);
    float across = abs(delta.x * -tangent.y + delta.y * tangent.x);
    float distanceToLine;
    if (vCap == 1u) {
        float alongSegment = clamp(along, 0.0, lineLength);
        distanceToLine = length(vec2(along - alongSegment, across)) - vRadius;
    } else {
        float extension = vCap == 2u ? vRadius : 0.0;
        vec2 q = abs(vec2(along - lineLength * 0.5, across)) -
                 vec2(lineLength * 0.5 + extension, vRadius);
        distanceToLine = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
    }
    fragColor = vColor * clamp(0.5 - distanceToLine, 0.0, 1.0);
}
