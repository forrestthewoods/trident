// ShadowMapViewer's HUD shader, from three.js examples/jsm/utils/ShadowMapViewer.js (MIT).
// Compiled with tools/compile_shader_material.py.

@vertex shadow_map_viewer
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment shadow_map_viewer
uniform float opacity;
uniform sampler2D tDiffuse;
varying vec2 vUv;
void main() {
    float depth = texture2D( tDiffuse, vUv ).r;
    gl_FragColor = vec4( vec3( 1.0 - depth ), opacity );
}
@end
