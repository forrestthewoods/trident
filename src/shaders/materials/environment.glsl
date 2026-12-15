// Shaders for environment maps, from three.js r187 (MIT):
// WebGLCubeRenderTarget.fromEquirectangularTexture, PMREMGenerator, ShaderLib.backgroundCube,
// and a cube mipmap generator (sokol has no generateMipmap). Compiled with
// tools/compile_shader_material.py.

// ---- WebGLCubeRenderTarget.fromEquirectangularTexture ----
@vertex cube_from_equirect
varying vec3 vWorldDirection;
vec3 transformDirection( in vec3 dir, in mat4 matrix ) {
	return normalize( ( matrix * vec4( dir, 0.0 ) ).xyz );
}
void main() {
	vWorldDirection = transformDirection( position, modelMatrix );
	vec3 transformed = vec3( position );
	vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
	gl_Position = projectionMatrix * mvPosition;
}
@end

@fragment cube_from_equirect
uniform sampler2D tEquirect;
varying vec3 vWorldDirection;
#include <common>
void main() {
	vec3 direction = normalize( vWorldDirection );
	vec2 sampleUV = equirectUv( direction );
	gl_FragColor = texture2D( tEquirect, sampleUV );
}
@end

// ---- ShaderLib.cube vertex shader, shared by the PMREM materials ----
@vertex pmrem_equirect
varying vec3 vWorldDirection;
#include <common>
void main() {
	vWorldDirection = transformDirection( position, modelMatrix );
	vec3 transformed = vec3( position );
	vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
	gl_Position = projectionMatrix * mvPosition;
	gl_Position.z = gl_Position.w; // set z to camera.far
}
@end

@fragment pmrem_equirect
varying vec3 vWorldDirection;
uniform sampler2D envMap;
#include <common>
void main() {
	// Average four subpixel samples to preserve small, bright features.
	vec3 direction = normalize( vWorldDirection );
	vec3 dx = dFdx( direction ) * 0.25;
	vec3 dy = dFdy( direction ) * 0.25;
	vec3 color = textureLod( envMap, equirectUv( normalize( direction - dx - dy ) ), 0.0 ).rgb;
	color += textureLod( envMap, equirectUv( normalize( direction + dx - dy ) ), 0.0 ).rgb;
	color += textureLod( envMap, equirectUv( normalize( direction - dx + dy ) ), 0.0 ).rgb;
	color += textureLod( envMap, equirectUv( normalize( direction + dx + dy ) ), 0.0 ).rgb;
	gl_FragColor = vec4( color * 0.25, 1.0 );
}
@end

@vertex pmrem_ggx
varying vec3 vWorldDirection;
#include <common>
void main() {
	vWorldDirection = transformDirection( position, modelMatrix );
	vec3 transformed = vec3( position );
	vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
	gl_Position = projectionMatrix * mvPosition;
	gl_Position.z = gl_Position.w;
}
@end

@fragment pmrem_ggx
#define GGX_SAMPLES 256u
varying vec3 vWorldDirection;
uniform samplerCube envMap;
uniform float roughness;
uniform float lodBias;
#include <common>
// Van der Corput radical inverse
float radicalInverse_VdC( uint bits ) {
	bits = ( bits << 16u ) | ( bits >> 16u );
	bits = ( ( bits & 0x55555555u ) << 1u ) | ( ( bits & 0xAAAAAAAAu ) >> 1u );
	bits = ( ( bits & 0x33333333u ) << 2u ) | ( ( bits & 0xCCCCCCCCu ) >> 2u );
	bits = ( ( bits & 0x0F0F0F0Fu ) << 4u ) | ( ( bits & 0xF0F0F0F0u ) >> 4u );
	bits = ( ( bits & 0x00FF00FFu ) << 8u ) | ( ( bits & 0xFF00FF00u ) >> 8u );
	return float( bits ) * 2.3283064365386963e-10; // / 0x100000000
}
// Hammersley sequence
vec2 hammersley( uint i, uint N ) {
	return vec2( float( i ) / float( N ), radicalInverse_VdC( i ) );
}
void main() {
	vec3 N = normalize( vWorldDirection );
	// For very low roughness, just sample the environment directly
	if ( roughness < 0.001 ) {
		gl_FragColor = vec4( textureLod( envMap, N, 0.0 ).rgb, 1.0 );
		return;
	}
	float alpha = roughness * roughness;
	float alpha2 = alpha * alpha;
	vec3 up = abs( N.z ) < 0.999 ? vec3( 0.0, 0.0, 1.0 ) : vec3( 1.0, 0.0, 0.0 );
	vec3 tangent = normalize( cross( up, N ) );
	vec3 bitangent = cross( N, tangent );
	vec3 prefilteredColor = vec3( 0.0 );
	float totalWeight = 0.0;
	for ( uint i = 0u; i < GGX_SAMPLES; i ++ ) {
		vec2 Xi = hammersley( i, GGX_SAMPLES );
		float invQ = 1.0 / ( 1.0 - Xi.x + alpha2 * Xi.x );
		float NdotL = ( 1.0 - Xi.x - alpha2 * Xi.x ) * invQ;
		if ( NdotL > 0.0 ) {
			float phi = 2.0 * PI * Xi.y;
			float sinTheta = 2.0 * alpha * sqrt( Xi.x * ( 1.0 - Xi.x ) ) * invQ;
			vec3 L = N * NdotL + ( tangent * cos( phi ) + bitangent * sin( phi ) ) * sinTheta;
			float d = alpha2 * invQ;
			float lod = max( log2( d ) + lodBias, 0.0 );
			prefilteredColor += textureLod( envMap, L, lod ).rgb * NdotL;
			totalWeight += NdotL;
		}
	}
	gl_FragColor = vec4( prefilteredColor / totalWeight, 1.0 );
}
@end

@vertex pmrem_integration
varying vec3 vWorldDirection;
#include <common>
void main() {
	vWorldDirection = transformDirection( position, modelMatrix );
	vec3 transformed = vec3( position );
	vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
	gl_Position = projectionMatrix * mvPosition;
	gl_Position.z = gl_Position.w;
}
@end

@fragment pmrem_integration
varying vec3 vWorldDirection;
uniform samplerCube envMap;
uniform float roughness;
uniform float sourceLod;
uniform int sourceSize;
void main() {
	vec3 N = normalize( vWorldDirection );
	float alpha = roughness * roughness;
	float alpha2 = alpha * alpha;
	float texelSize = 2.0 / float( sourceSize );
	vec3 prefilteredColor = vec3( 0.0 );
	float totalWeight = 0.0;
	// Pair opposite texels: only the one in N's hemisphere contributes.
	for ( int face = 0; face < 3; face ++ ) {
		for ( int y = 0; y < sourceSize; y ++ ) {
			for ( int x = 0; x < sourceSize; x ++ ) {
				vec2 uv = ( vec2( x, y ) + 0.5 ) * texelSize - 1.0;
				vec3 texelDirection = face == 0 ? vec3( 1.0, uv ) : ( face == 1 ? vec3( uv.x, 1.0, uv.y ) : vec3( uv, 1.0 ) );
				float invDistance = inversesqrt( 1.0 + dot( uv, uv ) );
				float NdotL = dot( N, texelDirection );
				texelDirection *= NdotL < 0.0 ? - 1.0 : 1.0;
				NdotL = abs( NdotL ) * invDistance;
				float d = 1.0 + alpha2 + ( alpha2 - 1.0 ) * NdotL;
				float weight = NdotL * invDistance * invDistance * invDistance / ( d * d );
				prefilteredColor += textureLod( envMap, texelDirection, sourceLod ).rgb * weight;
				totalWeight += weight;
			}
		}
	}
	gl_FragColor = vec4( prefilteredColor / totalWeight, 1.0 );
}
@end

// ---- ShaderLib.backgroundCube ----
@vertex background_cube
varying vec3 vWorldDirection;
#include <common>
void main() {
	vWorldDirection = transformDirection( position, modelMatrix );
	vec3 transformed = vec3( position );
	vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
	gl_Position = projectionMatrix * mvPosition;
	gl_Position.z = gl_Position.w; // set z to camera.far
}
@end

@fragment background_cube
uniform samplerCube envMap;
uniform float flipEnvMap;
uniform float backgroundBlurriness;
uniform float backgroundIntensity;
uniform mat3 backgroundRotation;
uniform float envMapMaxLod; // ENVMAP_MAX_LOD; 0 when the map is not a PMREM
varying vec3 vWorldDirection;
float roughnessToMip( const in float roughness ) {
	float r = clamp( roughness, 0.0, 1.0 );
	return envMapMaxLod * r * ( 2.0 - r );
}
void main() {
	vec4 texColor;
	if ( envMapMaxLod > 0.0 ) {
		texColor = textureLod( envMap, backgroundRotation * vWorldDirection, roughnessToMip( backgroundBlurriness ) );
	} else {
		texColor = textureCube( envMap, backgroundRotation * vWorldDirection );
	}
	texColor.rgb *= backgroundIntensity;
	gl_FragColor = texColor;
	#include <tonemapping_fragment>
	#include <colorspace_fragment>
}
@end

// ---- cube mipmaps: level `lod` of envMap, sampled at the texel centers of the target face ----
@vertex cube_mip
void main() {
	gl_Position = vec4( position.xy, 0.0, 1.0 );
}
@end

@fragment cube_mip
uniform samplerCube envMap;
uniform float face;
uniform float lod;
uniform float size;
void main() {
	// GL cube map face selection, inverted: (s, t) are the face's texture coordinates
	vec2 st = gl_FragCoord.xy / size * 2.0 - 1.0;
	float s = st.x, t = st.y;
	vec3 dir;
	if ( face < 0.5 ) dir = vec3( 1.0, - t, - s );
	else if ( face < 1.5 ) dir = vec3( - 1.0, - t, s );
	else if ( face < 2.5 ) dir = vec3( s, 1.0, t );
	else if ( face < 3.5 ) dir = vec3( s, - 1.0, - t );
	else if ( face < 4.5 ) dir = vec3( s, - t, 1.0 );
	else dir = vec3( - s, - t, - 1.0 );
	gl_FragColor = textureLod( envMap, dir, lod );
}
@end
