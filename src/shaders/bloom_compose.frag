#version 440

// Dual Kawase bloom, the last step: the glow grown to full size with eight taps and added to the frame.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Buf {
    vec4 target;  // xy: the frame's size in pixels
    vec4 texel;   // xy: half a texel of the glow, in uv
    vec4 params;  // z: strength, w: one over the levels summed into the glow
} u;
layout(binding = 1) uniform sampler2D base;
layout(binding = 2) uniform sampler2D glow;

void main()
{
    vec2 uv = gl_FragCoord.xy / u.target.xy;
    vec2 h = u.texel.xy;
    vec3 sum = textureLod(glow, uv + vec2(-2.0 * h.x, 0.0), 0.0).rgb;
    sum += textureLod(glow, uv + vec2(2.0 * h.x, 0.0), 0.0).rgb;
    sum += textureLod(glow, uv + vec2(0.0, -2.0 * h.y), 0.0).rgb;
    sum += textureLod(glow, uv + vec2(0.0, 2.0 * h.y), 0.0).rgb;
    sum += textureLod(glow, uv + vec2(-h.x, h.y), 0.0).rgb * 2.0;
    sum += textureLod(glow, uv + vec2(h.x, h.y), 0.0).rgb * 2.0;
    sum += textureLod(glow, uv + vec2(h.x, -h.y), 0.0).rgb * 2.0;
    sum += textureLod(glow, uv + vec2(-h.x, -h.y), 0.0).rgb * 2.0;
    vec3 lit = textureLod(base, uv, 0.0).rgb + sum / 12.0 * u.params.w * u.params.z;
    // A soft ceiling, so a glow over bright text does not wash it out
    fragColor = vec4(lit / (1.0 + max(lit - 1.0, 0.0)), 1.0);
}
