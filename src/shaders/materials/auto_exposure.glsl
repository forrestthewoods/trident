// AutoExposurePass shaders (trident addon; three.js has no auto exposure for WebGL).
// Written from first principles: average log luminance, temporal adaptation, exposure scale.
// Compiled with tools/compile_shader_material.py.


// Scene -> small target. Each output texel averages a 4x4 grid of bilinear taps over its
// footprint. r: weighted log2 luminance, g: weight (a center-weighted metering mask).
@vertex ae_luminance
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment ae_luminance
uniform sampler2D tDiffuse;
uniform float centerWeight;
varying vec2 vUv;
void main() {
    vec2 footprint = fwidth( vUv );
    float sum = 0.0;
    for ( int y = 0; y < 4; y ++ ) {
        for ( int x = 0; x < 4; x ++ ) {
            vec2 o = ( vec2( float( x ), float( y ) ) - 1.5 ) * 0.25 * footprint;
            vec3 c = texture2D( tDiffuse, vUv + o ).rgb;
            float l = dot( c, vec3( 0.2126, 0.7152, 0.0722 ) );
            sum += log2( max( l, 1e-5 ) );
        }
    }
    vec2 d = ( vUv - 0.5 ) * 2.0;
    float w = mix( 1.0, max( 0.0, 1.0 - dot( d, d ) * 0.5 ), centerWeight );
    gl_FragColor = vec4( sum / 16.0 * w, w, 0.0, 1.0 );
}
@end

// Downsample by 4 (or 2): four bilinear taps one source texel from the center.
@vertex ae_downsample
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment ae_downsample
uniform sampler2D tDiffuse;
uniform vec2 texelSize;
varying vec2 vUv;
void main() {
    vec4 s = texture2D( tDiffuse, vUv + vec2( - 1.0, - 1.0 ) * texelSize );
    s += texture2D( tDiffuse, vUv + vec2( 1.0, - 1.0 ) * texelSize );
    s += texture2D( tDiffuse, vUv + vec2( - 1.0, 1.0 ) * texelSize );
    s += texture2D( tDiffuse, vUv + vec2( 1.0, 1.0 ) * texelSize );
    gl_FragColor = s * 0.25;
}
@end

// Temporal adaptation in log2 space, toward the metered average, clamped to a range.
@vertex ae_adapt
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment ae_adapt
uniform sampler2D tAverage;
uniform sampler2D tPrevious;
uniform float deltaTime;
uniform float speedUp;
uniform float speedDown;
uniform float minLogLuminance;
uniform float maxLogLuminance;
uniform float reset;
varying vec2 vUv;
void main() {
    vec4 avg = texture2D( tAverage, vec2( 0.5 ) );
    float target = clamp( avg.r / max( avg.g, 1e-6 ), minLogLuminance, maxLogLuminance );
    float previous = texture2D( tPrevious, vec2( 0.5 ) ).r;
    float speed = target > previous ? speedUp : speedDown;
    float adapted = reset > 0.5 ? target : previous + ( target - previous ) * ( 1.0 - exp( - deltaTime * speed ) );
    gl_FragColor = vec4( adapted, target, 0.0, 1.0 );
}
@end

// Scale the HDR image so the adapted average lands on `key` (middle grey), plus compensation.
@vertex ae_apply
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment ae_apply
uniform sampler2D tDiffuse;
uniform sampler2D tAdapted;
uniform float key;
uniform float compensation;
varying vec2 vUv;
void main() {
    float adapted = texture2D( tAdapted, vec2( 0.5 ) ).r;
    float exposure = key * exp2( compensation - adapted );
    vec4 c = texture2D( tDiffuse, vUv );
    gl_FragColor = vec4( c.rgb * exposure, c.a );
}
@end
