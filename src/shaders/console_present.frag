#version 440

// Copies the console's cached screen pixel for pixel from the window of the ring it is in.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Buf {
    vec4 view;     // x: ring row at the window's top, y: window rows, z: cached width, w: 1 if y grows up
    vec4 target;   // x: target height
    vec4 clearColor;
    vec4 overlay;  // x: first window row it covers, y: its rows, z: its width
    vec4 backdrop; // x: 1 if a picture is behind the text, y: its brightness
} u;
layout(binding = 1) uniform sampler2D ring;
layout(binding = 2) uniform sampler2D overlay;
layout(binding = 3) uniform sampler2D backdrop;

void main()
{
    vec2 p = floor(gl_FragCoord.xy);
    if (u.view.w > 0.5) {
        p.y = u.target.x - 1.0 - p.y;
    }
    // stored as blue, green, red
    vec3 text;
    if (p.y >= u.overlay.x && p.y < u.overlay.x + u.overlay.y && p.x < u.overlay.z) {
        text = texelFetch(overlay, ivec2(int(p.x), int(p.y - u.overlay.x)), 0).bgr;
    } else if (p.x < u.view.z && p.y < u.view.y) {
        text = texelFetch(ring, ivec2(int(p.x), int(u.view.x + p.y)), 0).bgr;
    } else {
        text = u.clearColor.rgb;
    }
    if (u.backdrop.x > 0.5) {
        vec3 picture = texelFetch(backdrop, ivec2(p), 0).rgb * u.backdrop.y;
        // On a black background a text pixel is its colour times its coverage, so the brighter of the
        // two keeps text whole and edges smooth; on any other background only its exact colour gives way
        if (max(u.clearColor.r, max(u.clearColor.g, u.clearColor.b)) < 0.08) {
            text = max(text, picture);
        } else if (distance(text, u.clearColor.rgb) < 0.004) {
            text = picture;
        }
    }
    fragColor = vec4(text, 1.0);
}
