// GPUComputationRenderer pass-through program, ported from three.js
// examples/jsm/misc/GPUComputationRenderer.js (MIT License, Copyright 2010-2026 three.js authors).
// three.js adds `#define resolution vec2( sizeX, sizeY )`; this shader is compiled ahead of time,
// so here resolution is a uniform that GPUComputationRenderer sets.

@vertex gpucomputation_passthru
#include <gpucomputation_vertex>
@end

@fragment gpucomputation_passthru
uniform vec2 resolution;
uniform sampler2D passThruTexture;

void main() {

	vec2 uv = gl_FragCoord.xy / resolution.xy;

	gl_FragColor = texture2D( passThruTexture, uv );

}
@end
