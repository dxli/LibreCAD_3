#version 440
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vA;
layout(location = 2) in vec2 vB;
layout(location = 3) in vec2 vN0;
layout(location = 4) in vec2 vN1;
layout(location = 5) in vec2 vT0;
layout(location = 6) in vec2 vT1;
layout(location = 7) flat in uint vKind;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 delta = gl_FragCoord.xy - vA;
    float distanceToBoundary;
    if (vKind == 0u) {
        vec2 axis = vB - vA;
        float segmentLength = length(axis);
        float along = dot(delta, axis / segmentLength);
        if (along < 0.0 || along > segmentLength) discard;
        distanceToBoundary = dot(delta, vN0);
    } else {
        if (dot(delta, vN0) <= 0.0 || dot(delta, vN1) <= 0.0 ||
            dot(delta, vT0) >= 0.0 || dot(delta, vT1) >= 0.0) discard;
        distanceToBoundary = length(delta);
    }
    float coverage = clamp(0.5 - distanceToBoundary, 0.0, 1.0);
    if (coverage == 0.0) discard;
    fragColor = vColor * coverage;
}
