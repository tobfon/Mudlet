#version 440

// Dual Kawase bloom, a step down: half the size, five taps over a 4x4 block of the source.
// The method is Marius Bjørge's, "Bandwidth-Efficient Rendering", ARM, SIGGRAPH 2015.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Buf {
    vec4 target;  // xy: this target's size in pixels
    vec4 texel;   // xy: how far the taps reach, in the source's uv
    vec4 params;  // x: 1 on the first step, which keeps only what glows; y: the brightness knee
} u;
layout(binding = 1) uniform sampler2D source;

vec3 tap(vec2 uv)
{
    vec3 c = textureLod(source, uv, 0.0).rgb;
    // Glow grows with brightness: grey text a faint haze, bright colours a halo
    if (u.params.x > 0.5) {
        c *= smoothstep(0.0, u.params.y, max(c.r, max(c.g, c.b)));
    }
    return c;
}

void main()
{
    vec2 uv = gl_FragCoord.xy / u.target.xy;
    vec2 o = u.texel.xy;
    vec3 sum = tap(uv) * 4.0;
    sum += tap(uv + vec2(-o.x, -o.y));
    sum += tap(uv + vec2(o.x, -o.y));
    sum += tap(uv + vec2(-o.x, o.y));
    sum += tap(uv + vec2(o.x, o.y));
    fragColor = vec4(sum / 8.0, 1.0);
}
