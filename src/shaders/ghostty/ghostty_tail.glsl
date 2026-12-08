
void main()
{
    if (gu.flags.w == 0) {
        ghosttyOut = texture(iChannel0, gl_FragCoord.xy / iResolution.xy);
        return;
    }
    mainImage(ghosttyOut, gl_FragCoord.xy);
}
