// Phosphor: the look of text on a CRT, without bending the picture.
// A Ghostty custom shader: fine scanlines, a faint red, green and blue mask, the phosphor's own
// small glow, and edges a little darker than the middle.

// MUDLET_AMOUNT, from "phosphor:0.5", scales all of it; Mudlet defines it before this file.

const float PHOSPHOR_SCANLINE = clamp(0.22 * MUDLET_AMOUNT, 0.0, 0.9);   // how dark the gaps between scanlines are
const float PHOSPHOR_PERIOD = 3.0;                                       // device pixels from one scanline to the next
const float PHOSPHOR_MASK = clamp(0.10 * MUDLET_AMOUNT, 0.0, 0.5);       // strength of the colour mask
const float PHOSPHOR_GLOW = 0.35 * MUDLET_AMOUNT;                        // the phosphor's own glow
const float PHOSPHOR_VIGNETTE = clamp(0.18 * MUDLET_AMOUNT, 0.0, 0.9);   // how much darker the corners are

void mainImage(out vec4 fragColor, in vec2 fragCoord)
{
    vec2 uv = fragCoord / iResolution.xy;
    vec3 c = texture(iChannel0, uv).rgb;

    // A lit phosphor bleeds a little into its neighbours
    vec3 near = textureLod(iChannel0, uv, 1.0).rgb * 0.6 + textureLod(iChannel0, uv, 2.0).rgb * 0.4;
    c += near * near * PHOSPHOR_GLOW;

    // Scanlines: bright lines keep more of their light, as a lit phosphor spreads into the gap
    float line = 0.5 + 0.5 * cos(6.2831853 * fragCoord.y / PHOSPHOR_PERIOD);
    float peak = max(c.r, max(c.g, c.b));
    c *= 1.0 - PHOSPHOR_SCANLINE * line * (1.0 - 0.5 * clamp(peak, 0.0, 1.0));

    // An aperture grille: each column leans to red, green or blue
    float column = floor(mod(fragCoord.x, 3.0));
    vec3 lit = vec3(equal(vec3(column), vec3(0.0, 1.0, 2.0)));
    c *= vec3(1.0 - PHOSPHOR_MASK) + lit * (2.0 * PHOSPHOR_MASK);

    vec2 centred = uv * 2.0 - 1.0;
    c *= 1.0 - PHOSPHOR_VIGNETTE * dot(centred * centred, vec2(0.5));

    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
