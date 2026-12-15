// Post-processing shaders, ported from three.js (MIT License, Copyright 2010-2026 three.js
// authors): examples/jsm/shaders/CopyShader.js, LuminosityHighPassShader.js, OutputShader.js
// and the blur / composite materials of examples/jsm/postprocessing/UnrealBloomPass.js.
// Compiled with tools/compile_shader_material.py.
//
// Differences from three.js: float arrays are vec4 arrays (.x), and the separable blur takes its
// kernel size from a uniform instead of a KERNEL_PAIRS define, so one program serves every mip.

@vertex copy
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment copy
uniform float opacity;
uniform sampler2D tDiffuse;
varying vec2 vUv;
void main() {
    vec4 texel = texture2D( tDiffuse, vUv );
    gl_FragColor = opacity * texel;
}
@end

@vertex luminosity_high_pass
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment luminosity_high_pass
#include <common>
uniform sampler2D tDiffuse;
uniform vec3 defaultColor;
uniform float defaultOpacity;
uniform float luminosityThreshold;
uniform float smoothWidth;
varying vec2 vUv;
void main() {
    vec4 texel = texture2D( tDiffuse, vUv );
    float v = luminance( texel.xyz );
    vec4 outputColor = vec4( defaultColor.rgb, defaultOpacity );
    float alpha = smoothstep( luminosityThreshold, luminosityThreshold + smoothWidth, v );
    gl_FragColor = mix( outputColor, texel, alpha );
}
@end

@vertex separable_blur
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment separable_blur
varying vec2 vUv;
uniform sampler2D colorTexture;
uniform vec2 invSize;
uniform vec2 direction;
uniform float centerWeight;
uniform float kernelPairs;
uniform vec4 gaussianOffsets[11];
uniform vec4 gaussianWeights[11];
void main() {
    vec3 diffuseSum = texture2D( colorTexture, vUv ).rgb * centerWeight;
    int pairs = int( kernelPairs );
    for ( int i = 0; i < 11; i ++ ) {
        if ( i >= pairs ) break;
        vec2 uvOffset = direction * invSize * gaussianOffsets[ i ].x;
        vec3 sample1 = texture2D( colorTexture, vUv + uvOffset ).rgb;
        vec3 sample2 = texture2D( colorTexture, vUv - uvOffset ).rgb;
        diffuseSum += ( sample1 + sample2 ) * gaussianWeights[ i ].x;
    }
    gl_FragColor = vec4( diffuseSum, 1.0 );
}
@end

@vertex bloom_composite
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment bloom_composite
varying vec2 vUv;
uniform sampler2D blurTexture1;
uniform sampler2D blurTexture2;
uniform sampler2D blurTexture3;
uniform sampler2D blurTexture4;
uniform sampler2D blurTexture5;
uniform float bloomStrength;
uniform float bloomRadius;
uniform vec4 bloomFactors[5];
uniform vec4 bloomTintColors[5];
float lerpBloomFactor( const in float factor ) {
    float mirrorFactor = 1.2 - factor;
    return mix( factor, mirrorFactor, bloomRadius );
}
void main() {
    vec3 bloom = 3.0 * bloomStrength * (
        lerpBloomFactor( bloomFactors[ 0 ].x ) * bloomTintColors[ 0 ].xyz * texture2D( blurTexture1, vUv ).rgb +
        lerpBloomFactor( bloomFactors[ 1 ].x ) * bloomTintColors[ 1 ].xyz * texture2D( blurTexture2, vUv ).rgb +
        lerpBloomFactor( bloomFactors[ 2 ].x ) * bloomTintColors[ 2 ].xyz * texture2D( blurTexture3, vUv ).rgb +
        lerpBloomFactor( bloomFactors[ 3 ].x ) * bloomTintColors[ 3 ].xyz * texture2D( blurTexture4, vUv ).rgb +
        lerpBloomFactor( bloomFactors[ 4 ].x ) * bloomTintColors[ 4 ].xyz * texture2D( blurTexture5, vUv ).rgb
    );
    float bloomAlpha = max( bloom.r, max( bloom.g, bloom.b ) );
    gl_FragColor = vec4( bloom, bloomAlpha );
}
@end

@vertex output
varying vec2 vUv;
void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment output
uniform sampler2D tDiffuse;
uniform float toneMappingExposure;
uniform float toneMappingType;   // TriToneMapping id, as tonemapping_pars_fragment numbers them
uniform float srgbTransfer;
#define TRI_TONE_MAPPING_TYPE toneMappingType
#define TRI_TONE_MAPPING_EXPOSURE toneMappingExposure
#include <tonemapping_pars_fragment>
#include <colorspace_pars_fragment>
varying vec2 vUv;
void main() {
    gl_FragColor = texture2D( tDiffuse, vUv );
    gl_FragColor.rgb = toneMapping( gl_FragColor.rgb );
    if ( srgbTransfer > 0.5 ) gl_FragColor = sRGBTransferOETF( gl_FragColor );
}
@end
