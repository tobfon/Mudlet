#version 440

// Ghostty's custom-shader interface (1.4), mapped onto one uniform block. Positions in device
// pixels with y down; colours sRGB. Ghostty's documentation: https://ghostty.org/docs/config/reference#custom-shader
layout(location = 0) out vec4 ghosttyOut;

layout(std140, binding = 0) uniform Ghostty {
    vec4 res;          // xy: target size in pixels, z: 1 if y grows up in gl_FragCoord
    vec4 cur;          // current cursor: bottom-left x, y, width, height
    vec4 prev;
    vec4 curColor;
    vec4 prevColor;
    vec4 cursorText;
    vec4 fg;
    vec4 bg;
    vec4 times;        // x: iTime, y: iTimeCursorChange, z: iTimeFocus
    ivec4 flags;       // x: cursor visible, y: focused, z: cursor style, w: effects on
} gu;
layout(binding = 1) uniform sampler2D iChannel0;

#define iResolution vec3(gu.res.xy, 1.0)
#define iTime gu.times.x
#define iTimeCursorChange gu.times.y
#define iTimeFocus gu.times.z
#define iCurrentCursor gu.cur
#define iPreviousCursor gu.prev
#define iCurrentCursorColor gu.curColor
#define iPreviousCursorColor gu.prevColor
#define iCursorText gu.cursorText.rgb
#define iForegroundColor gu.fg.rgb
#define iBackgroundColor gu.bg.rgb
#define iCursorVisible gu.flags.x
#define iFocus gu.flags.y
#define iCurrentCursorStyle gu.flags.z
#define CURSORSTYLE_BLOCK 0
#define CURSORSTYLE_BLOCK_HOLLOW 1
#define CURSORSTYLE_BAR 2
#define CURSORSTYLE_UNDERLINE 3
#define Y_UP (gu.res.z > 0.5)
