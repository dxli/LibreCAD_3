#version 440
layout(location = 0) in vec2 texCoord;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D imageTexture;
void main() { fragColor = texture(imageTexture, texCoord); }
