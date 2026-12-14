// renderer.clearDepth() inside an open pass: a fullscreen triangle at the far plane that
// writes depth only. Compiled with tools/compile_shader_material.py.

@vertex clear_depth
void main() {
    gl_Position = vec4( position.xy, 1.0, 1.0 );
}
@end

@fragment clear_depth
void main() {
    gl_FragColor = vec4( 0.0 );
}
@end
