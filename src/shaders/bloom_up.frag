#version 440

// Dual Kawase bloom, a step up: the smaller level grown with eight taps, and this size's own step
// down added back, so the glow keeps a tight core under its wide haze.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Buf {
    vec4 target;  // xy: this target's size in pixels
    vec4 texel;   // xy: half a texel of the smaller level, in uv
    vec4 params;
} u;
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D detail;

void main()
{
    vec2 uv = gl_FragCoord.xy / u.target.xy;
    vec2 h = u.texel.xy;
    vec3 sum = textureLod(source, uv + vec2(-2.0 * h.x, 0.0), 0.0).rgb;
    sum += textureLod(source, uv + vec2(2.0 * h.x, 0.0), 0.0).rgb;
    sum += textureLod(source, uv + vec2(0.0, -2.0 * h.y), 0.0).rgb;
    sum += textureLod(source, uv + vec2(0.0, 2.0 * h.y), 0.0).rgb;
    sum += textureLod(source, uv + vec2(-h.x, h.y), 0.0).rgb * 2.0;
    sum += textureLod(source, uv + vec2(h.x, h.y), 0.0).rgb * 2.0;
    sum += textureLod(source, uv + vec2(h.x, -h.y), 0.0).rgb * 2.0;
    sum += textureLod(source, uv + vec2(-h.x, -h.y), 0.0).rgb * 2.0;
    fragColor = vec4(sum / 12.0 + textureLod(detail, uv, 0.0).rgb, 1.0);
}
