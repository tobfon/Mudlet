#version 440

// Copies the console's cached screen pixel for pixel from the window of the ring it is in, over what
// shows through behind the console where the screen is see-through.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Buf {
    vec4 view;     // x: ring row at the window's top, y: window rows, z: cached width, w: 1 if y grows up
    vec4 target;   // x: target height
    vec4 clearColor; // premultiplied
    vec4 overlay;  // x: first window row it covers, y: its rows, z: its width
    vec4 backdrop; // x: 1 if something shows through behind the text, y: the text's brightness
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
    // Stored as blue, green, red, alpha and premultiplied; an opaque screen's alpha is always 1
    vec4 text;
    if (p.y >= u.overlay.x && p.y < u.overlay.x + u.overlay.y && p.x < u.overlay.z) {
        text = texelFetch(overlay, ivec2(int(p.x), int(p.y - u.overlay.x)), 0).bgra;
    } else if (p.x < u.view.z && p.y < u.view.y) {
        text = texelFetch(ring, ivec2(int(p.x), int(u.view.x + p.y)), 0).bgra;
    } else {
        text = u.clearColor;
    }
    vec3 behind = u.backdrop.x > 0.5 ? texelFetch(backdrop, ivec2(p), 0).rgb : vec3(0.0);
    fragColor = vec4(text.rgb * u.backdrop.y + behind * (1.0 - text.a), 1.0);
}
