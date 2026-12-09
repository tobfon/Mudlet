// Bloom: bright text glows softly in its own colour.
// A Ghostty custom shader. The glow is read from the frame's smaller copies (its mip levels),
// which Mudlet makes for each effect; elsewhere every level reads as the frame itself.
// MUDLET_AMOUNT, from "bloom:0.6", scales the glow; Mudlet defines it before this file.

const float BLOOM_STRENGTH = 0.85 * MUDLET_AMOUNT;   // how much glow is added
const float BLOOM_KNEE = 0.30;       // brightness below which a colour barely glows
const float BLOOM_SPREAD = 1.0;      // texels of each level between the taps

vec3 bloomLevel(vec2 uv, float lod)
{
    vec2 texel = BLOOM_SPREAD * exp2(lod) / iResolution.xy;
    vec3 sum = textureLod(iChannel0, uv, lod).rgb * 2.0;
    sum += textureLod(iChannel0, uv + vec2(texel.x, texel.y), lod).rgb;
    sum += textureLod(iChannel0, uv + vec2(-texel.x, texel.y), lod).rgb;
    sum += textureLod(iChannel0, uv + vec2(texel.x, -texel.y), lod).rgb;
    sum += textureLod(iChannel0, uv + vec2(-texel.x, -texel.y), lod).rgb;
    return sum / 6.0;
}

// Glow grows with brightness, so grey text gives a faint haze and bright colours a halo
vec3 bloomWeight(vec3 c)
{
    float peak = max(c.r, max(c.g, c.b));
    return c * smoothstep(0.0, BLOOM_KNEE, peak);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord)
{
    vec2 uv = fragCoord / iResolution.xy;
    vec3 base = texture(iChannel0, uv).rgb;
    vec3 glow = bloomWeight(bloomLevel(uv, 1.0)) * 0.30
              + bloomWeight(bloomLevel(uv, 2.0)) * 0.30
              + bloomWeight(bloomLevel(uv, 3.0)) * 0.25
              + bloomWeight(bloomLevel(uv, 4.0)) * 0.15;
    // Added with a soft ceiling, so a glow over bright text does not wash it out
    vec3 lit = base + glow * BLOOM_STRENGTH;
    fragColor = vec4(lit / (1.0 + max(lit - 1.0, 0.0)), 1.0);
}
