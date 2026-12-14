// VSMShadowMap blur passes, ported from three.js src/renderers/shaders/ShaderLib/vsm.glsl.js
// (MIT License, Copyright 2010-2026 three.js authors).
//
// Differences from three.js: VSM_SAMPLES is the `samples` uniform (shadow.blurSamples) instead
// of a define, and the vertical pass reads depth from a float color target that holds
// 1 - depth (MeshDepthMaterial's BasicDepthPacking output) instead of a depth texture.

@vertex vsm_vertical
void main() {

	gl_Position = vec4( position, 1.0 );

}
@end

@fragment vsm_vertical
uniform sampler2D shadow_pass;
uniform vec2 resolution;
uniform float radius;
uniform float samples;

void main() {

	float mean = 0.0;
	float squared_mean = 0.0;

	float uvStride = samples <= 1.0 ? 0.0 : 2.0 / ( samples - 1.0 );
	float uvStart = samples <= 1.0 ? 0.0 : - 1.0;
	for ( float i = 0.0; i < samples; i ++ ) {

		float uvOffset = uvStart + i * uvStride;

		float depth = 1.0 - texture2D( shadow_pass, ( gl_FragCoord.xy + vec2( 0.0, uvOffset ) * radius ) / resolution ).r;
		mean += depth;
		squared_mean += depth * depth;

	}

	mean = mean / samples;
	squared_mean = squared_mean / samples;

	float std_dev = sqrt( max( 0.0, squared_mean - mean * mean ) );

	gl_FragColor = vec4( mean, std_dev, 0.0, 1.0 );

}
@end

@vertex vsm_horizontal
void main() {

	gl_Position = vec4( position, 1.0 );

}
@end

@fragment vsm_horizontal
uniform sampler2D shadow_pass;
uniform vec2 resolution;
uniform float radius;
uniform float samples;

void main() {

	float mean = 0.0;
	float squared_mean = 0.0;

	float uvStride = samples <= 1.0 ? 0.0 : 2.0 / ( samples - 1.0 );
	float uvStart = samples <= 1.0 ? 0.0 : - 1.0;
	for ( float i = 0.0; i < samples; i ++ ) {

		float uvOffset = uvStart + i * uvStride;

		vec2 distribution = texture2D( shadow_pass, ( gl_FragCoord.xy + vec2( uvOffset, 0.0 ) * radius ) / resolution ).rg;
		mean += distribution.x;
		squared_mean += distribution.y * distribution.y + distribution.x * distribution.x;

	}

	mean = mean / samples;
	squared_mean = squared_mean / samples;

	float std_dev = sqrt( max( 0.0, squared_mean - mean * mean ) );

	gl_FragColor = vec4( mean, std_dev, 0.0, 1.0 );

}
@end
