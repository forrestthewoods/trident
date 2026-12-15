// afterlight example: the final image pass, written for trident (no code from Afterlight).
// Compiled by tools/compile_shader_material.py into post.glsl.h.
//
// Input: the scene in linear HDR (tScene) and its depth (tDepth). In one full-screen pass:
//  - sun shafts (al_fog, half resolution): the view ray is marched through the sun's shadow
//    map; every lit step adds in-scattered sunlight (Henyey-Greenstein phase), the whole ray
//    attenuates the surface. The final pass blurs it while upsampling;
//  - a camera lens: barrel distortion, color fringing toward the edges, vignette, a glow and
//    a ghost ring around the sun when it is in view;
//  - wet floors: the scene's alpha carries a wetness level (written by the materials);
//    up-facing wet pixels trace a reflected ray through the depth buffer (screen-space
//    reflections) and blend it in by Fresnel, standing water everywhere, puddles elsewhere;
//  - ambient occlusion (al_fog, half resolution, from the depth buffer), folded into the
//    shafts' transmittance;
//  - auto exposure: the scene is metered on the GPU (AutoExposurePass) and partly compensated;
//  - tone mapping and sRGB output (renderer settings), then film grain.

@vertex al_post
varying vec2 vUv;
void main() {
	vUv = uv;
	gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment al_fog
#include "post_common.glsl"
void main() {
	// shafts in rgb; alpha = transmittance times ambient occlusion (both multiply the surface)
	vec4 f = shafts > 0.5 ? fogTerms( vUv ) : vec4( 0.0, 0.0, 0.0, 1.0 );
	f.a *= ambientOcclusion( vUv );
	gl_FragColor = f;
}
@end

@vertex al_fog
varying vec2 vUv;
void main() {
	vUv = uv;
	gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment al_post
#include "post_common.glsl"
void main() {
	float aspect = resolution.x / resolution.y;
	vec2 c = vUv - 0.5;
	vec2 ca = vec2( c.x * aspect, c.y );
	float r2 = dot( ca, ca );
	float edge2 = 0.25 * ( aspect * aspect + 1.0 );
	// barrel: sample further out toward the edges, scaled so the corners stay in frame
	vec2 uv = 0.5 + c * ( 1.0 + distortion * r2 ) / ( 1.0 + distortion * edge2 );
	vec2 shift = ( uv - 0.5 ) * fringe * r2;

	vec3 color;
	vec4 center = texture2D( tScene, uv );
	color.g = center.g;
	color.r = texture2D( tScene, uv + shift ).r;
	color.b = texture2D( tScene, uv - shift ).b;
	color = algae( uv, color );
	if ( reflections > 2.5 ) { gl_FragColor = vec4( wet( uv, color, center.a ), 1.0 ); return; }
	color = wet( uv, color, center.a );
	if ( reflections > 1.5 && reflections < 2.5 ) color = vec3( ( 1.0 - center.a ) * 4.0 / 3.0, center.a, 0.0 ) * 0.3;   // debug: wetness (reflections=3: puddle amount, zone, puddled)
	{
		// the half-resolution march (and occlusion), smoothed by a 3x3 tent while upsampling
		vec4 f = vec4( 0.0 );
		for ( int j = -1; j <= 1; j++ )
			for ( int i = -1; i <= 1; i++ ) {
				float w = ( 2.0 - abs( float( i ) ) ) * ( 2.0 - abs( float( j ) ) );
				f += texture2D( tFog, uv + vec2( float( i ), float( j ) ) * fogTexel ) * w;
			}
		f /= 16.0;
		if ( autoExposure.w > 2.5 ) { gl_FragColor = vec4( vec3( f.a ), 1.0 ); return; }
		color = color * f.a + f.rgb;
	}

	if ( sunScreen.z > 0.5 && flare > 0.0 ) {
		// how much of the sun is unblocked: a few depth taps around its position
		float open = 0.0;
		for ( int i = 0; i < 5; i++ ) {
			vec2 o = vec2( float( i - 2 ) * 0.006, float( ( i * 3 ) % 5 - 2 ) * 0.006 * aspect );
			// open sky, or sky seen through the (dusty) glass
			vec3 behind = texture2D( tScene, sunScreen.xy + o ).rgb;
			float lum = dot( behind, vec3( 0.2126, 0.7152, 0.0722 ) );
			open += max( step( 0.99999, texture2D( tDepth, sunScreen.xy + o ).r ), smoothstep( 0.5, 1.5, lum ) );
		}
		open = sqrt( open / 5.0 );   // a sun half hidden by mullions still flares
		vec2 d = ( uv - sunScreen.xy ) * vec2( aspect, 1.0 );
		float r = length( d );
		float glow = exp( -r * 9.0 ) * 0.6 + exp( -r * 40.0 ) + exp( -r * 160.0 ) * 4.0;
		// a six-pointed star from the aperture blades
		float a = atan( d.y, d.x );
		float star = ( pow( abs( cos( a * 3.0 ) ), 300.0 ) + pow( abs( cos( a * 3.0 + 0.5236 ) ), 600.0 ) * 0.3 ) * exp( -r * 5.5 ) * 1.6;
		glow += star;
		vec2 ghostAt = ( 0.5 - sunScreen.xy ) * 1.4 + 0.5;   // a ring mirrored through the center
		float ring = length( ( uv - ghostAt ) * vec2( aspect, 1.0 ) );
		float ghost = exp( -pow( ( ring - 0.12 ) * 28.0, 2.0 ) ) * 0.15;
		color += sunColor * flare * open * ( glow + ghost * vec3( 0.6, 0.9, 1.0 ) );
	}

	color *= whiteBalance;
	// the eye adapts: darker views open up, bright ones close down (partly, like a camera's auto exposure)
	float adapted = texture2D( tAdapted, vec2( 0.5 ) ).r;
	color *= exp2( clamp( ( autoExposure.x - adapted ) * autoExposure.y, -autoExposure.z, autoExposure.z ) );
	if ( autoExposure.w > 0.5 ) { gl_FragColor = vec4( vec3( -adapted / 10.0 ), 1.0 ); return; }
	color *= mix( 1.0, smoothstep( 1.25, 0.2, sqrt( r2 ) ), vignette );
	gl_FragColor = vec4( color, 1.0 );
	#include <tonemapping_fragment>
	#include <colorspace_fragment>
	// grade in display space: an S-curve for contrast, then saturation
	vec3 g = clamp( gl_FragColor.rgb, 0.0, 1.0 );
	g = mix( g, g * g * ( 3.0 - 2.0 * g ), contrast );
	float luma = dot( g, vec3( 0.2126, 0.7152, 0.0722 ) );
	gl_FragColor.rgb = mix( vec3( luma ), g, saturation );
	float n = fract( sin( dot( gl_FragCoord.xy + fract( time * 7.13 ) * 113.0, vec2( 12.9898, 78.233 ) ) ) * 43758.5453 );
	gl_FragColor.rgb += ( n - 0.5 ) * grain;
	if ( frame > 0.0 ) {
		// the gate of an old lens: a rounded rectangle, a soft dark edge
		vec2 q = abs( vUv - 0.5 ) * vec2( aspect, 1.0 ) - ( vec2( 0.5 * aspect, 0.5 ) - 0.035 );
		float d = length( max( q, 0.0 ) ) + min( max( q.x, q.y ), 0.0 ) - 0.035;
		gl_FragColor.rgb *= mix( 1.0, smoothstep( 0.004, -0.012, d ), frame );
	}
}
@end

@vertex al_taa
varying vec2 vUv;
void main() {
	vUv = uv;
	gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

// Temporal anti-aliasing. The camera's projection moves by a sub-pixel offset every frame;
// each pixel finds where its surface was last frame (the scene is static: depth and the last
// frame's view-projection are enough), takes the accumulated color from there, keeps it within
// the range of this frame's 3x3 neighbourhood (so moving edges do not smear), and blends in a
// little of the new frame.
@fragment al_taa
uniform sampler2D tCurrent;
uniform sampler2D tHistory;
uniform sampler2D tDepthT;
uniform mat4 projInverseT;
uniform mat4 camWorldT;
uniform mat4 prevViewProj;
uniform vec2 texel;
uniform float blend;     // weight of the new frame; 1 = no history
varying vec2 vUv;
vec3 tame( vec3 c ) { return c / ( 1.0 + max( c.r, max( c.g, c.b ) ) ); }      // keeps bright pixels from dominating
vec3 untame( vec3 c ) { return c / max( 1.0 - max( c.r, max( c.g, c.b ) ), 1e-4 ); }
void main() {
	vec4 cur = texture2D( tCurrent, vUv );
	vec3 c = tame( cur.rgb );
	vec3 lo = c, hi = c, m1 = vec3( 0.0 ), m2 = vec3( 0.0 );
	for ( int j = -1; j <= 1; j++ )
		for ( int i = -1; i <= 1; i++ ) {
			vec3 n = tame( texture2D( tCurrent, vUv + vec2( float( i ), float( j ) ) * texel ).rgb );
			lo = min( lo, n ); hi = max( hi, n );
			m1 += n; m2 += n * n;
		}
	// a variance box, tighter than min/max where the neighbourhood is flat
	vec3 mu = m1 / 9.0, sigma = sqrt( max( m2 / 9.0 - mu * mu, 0.0 ) );
	lo = max( lo, mu - 1.25 * sigma ); hi = min( hi, mu + 1.25 * sigma );

	float depth = texture2D( tDepthT, vUv ).r;
	vec4 v = projInverseT * vec4( vUv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0 );
	vec3 world = ( camWorldT * vec4( v.xyz / v.w, 1.0 ) ).xyz;
	vec4 pc = prevViewProj * vec4( world, 1.0 );
	vec2 prevUv = pc.xy / pc.w * 0.5 + 0.5;
	float w = blend;
	vec3 h = c;
	if ( pc.w > 0.0 && all( greaterThanEqual( prevUv, vec2( 0.0 ) ) ) && all( lessThanEqual( prevUv, vec2( 1.0 ) ) ) ) {
		h = clamp( tame( texture2D( tHistory, prevUv ).rgb ), lo, hi );
	} else {
		w = 1.0;
	}
	gl_FragColor = vec4( untame( mix( h, c, w ) ), cur.a );
}
@end
