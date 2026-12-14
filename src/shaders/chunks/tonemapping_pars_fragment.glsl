// three.js ShaderChunk "tonemapping_pars_fragment" (MIT). The renderer sets tri_output:
// x: tone mapping (0 none, 1 Linear, 2 Reinhard, 3 Cineon, 4 ACESFilmic, 5 AgX, 6 Neutral),
// y: toneMappingExposure, z: 1 for sRGB output. Tone mapping is 0 unless the material is
// toneMapped and draws to the screen, like three.js's TONE_MAPPING define.
// A shader can pick the tone mapping itself (OutputPass) by defining TRI_TONE_MAPPING_TYPE and
// TRI_TONE_MAPPING_EXPOSURE before including this chunk.
#ifndef TRI_TONE_MAPPING_TYPE
#define TRI_TONE_MAPPING_TYPE tri_output.x
#define TRI_TONE_MAPPING_EXPOSURE tri_output.y
#endif
vec3 RRTAndODTFit( vec3 v ) {
	vec3 a = v * ( v + 0.0245786 ) - 0.000090537;
	vec3 b = v * ( 0.983729 * v + 0.4329510 ) + 0.238081;
	return a / b;
}
vec3 toneMapping( vec3 color ) {
	float type = TRI_TONE_MAPPING_TYPE;
	float exposure = TRI_TONE_MAPPING_EXPOSURE;
	if ( type < 0.5 ) return color;
	if ( type < 1.5 ) return clamp( exposure * color, 0.0, 1.0 );
	if ( type < 2.5 ) { color *= exposure; return clamp( color / ( vec3( 1.0 ) + color ), 0.0, 1.0 ); }
	if ( type < 3.5 ) {
		color *= exposure;
		color = max( vec3( 0.0 ), color - 0.004 );
		return pow( ( color * ( 6.2 * color + 0.5 ) ) / ( color * ( 6.2 * color + 1.7 ) + 0.06 ), vec3( 2.2 ) );
	}
	if ( type < 4.5 ) {
		const mat3 ACESInputMat = mat3( vec3( 0.59719, 0.07600, 0.02840 ), vec3( 0.35458, 0.90834, 0.13383 ), vec3( 0.04823, 0.01566, 0.83777 ) );
		const mat3 ACESOutputMat = mat3( vec3( 1.60475, -0.10208, -0.00327 ), vec3( -0.53108, 1.10813, -0.07276 ), vec3( -0.07367, -0.00605, 1.07602 ) );
		color *= exposure / 0.6;
		color = ACESInputMat * color;
		color = RRTAndODTFit( color );
		color = ACESOutputMat * color;
		return clamp( color, 0.0, 1.0 );
	}
	if ( type < 5.5 ) {
		const mat3 LINEAR_REC2020_TO_LINEAR_SRGB = mat3( vec3( 1.6605, -0.1246, -0.0182 ), vec3( -0.5876, 1.1329, -0.1006 ), vec3( -0.0728, -0.0083, 1.1187 ) );
		const mat3 LINEAR_SRGB_TO_LINEAR_REC2020 = mat3( vec3( 0.6274, 0.0691, 0.0164 ), vec3( 0.3293, 0.9195, 0.0880 ), vec3( 0.0433, 0.0113, 0.8956 ) );
		const mat3 AgXInsetMatrix = mat3( vec3( 0.856627153315983, 0.137318972929847, 0.11189821299995 ), vec3( 0.0951212405381588, 0.761241990602591, 0.0767994186031903 ), vec3( 0.0482516061458583, 0.101439036467562, 0.811302368396859 ) );
		const mat3 AgXOutsetMatrix = mat3( vec3( 1.1271005818144368, -0.1413297634984383, -0.14132976349843826 ), vec3( -0.11060664309660323, 1.157823702216272, -0.11060664309660294 ), vec3( -0.016493938717834573, -0.016493938717834257, 1.2519364065950405 ) );
		const float AgxMinEv = -12.47393;
		const float AgxMaxEv = 4.026069;
		color *= exposure;
		color = LINEAR_SRGB_TO_LINEAR_REC2020 * color;
		color = AgXInsetMatrix * color;
		color = max( color, 1e-10 );
		color = log2( color );
		color = ( color - AgxMinEv ) / ( AgxMaxEv - AgxMinEv );
		color = clamp( color, 0.0, 1.0 );
		vec3 x2 = color * color;
		vec3 x4 = x2 * x2;
		color = 15.5 * x4 * x2 - 40.14 * x4 * color + 31.96 * x4 - 6.868 * x2 * color + 0.4298 * x2 + 0.1191 * color - 0.00232;
		color = AgXOutsetMatrix * color;
		color = pow( max( vec3( 0.0 ), color ), vec3( 2.2 ) );
		color = LINEAR_REC2020_TO_LINEAR_SRGB * color;
		return clamp( color, 0.0, 1.0 );
	}
	const float StartCompression = 0.8 - 0.04;
	const float Desaturation = 0.15;
	color *= exposure;
	float x = min( color.r, min( color.g, color.b ) );
	float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
	color -= offset;
	float peak = max( color.r, max( color.g, color.b ) );
	if ( peak < StartCompression ) return color;
	float d = 1.0 - StartCompression;
	float newPeak = 1.0 - d * d / ( peak + d - StartCompression );
	color *= newPeak / peak;
	float g = 1.0 - 1.0 / ( Desaturation * ( peak - newPeak ) + 1.0 );
	return mix( color, vec3( newPeak ), g );
}
