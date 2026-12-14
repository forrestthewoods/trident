// afterlight example: the final image pass, written for trident (no code from Afterlight).
// Compiled by tools/compile_shader_material.py into post.glsl.h.
//
// Input: the scene in linear HDR (tScene) and its depth (tDepth). In one full-screen pass:
//  - sun shafts: the view ray is marched through the sun's shadow map; every lit step adds
//    in-scattered sunlight (Henyey-Greenstein phase), the whole ray attenuates the surface;
//  - a camera lens: barrel distortion, color fringing toward the edges, vignette, a glow and
//    a ghost ring around the sun when it is in view;
//  - wet floors: the scene's alpha carries a wetness level (written by the materials);
//    up-facing wet pixels trace a reflected ray through the depth buffer (screen-space
//    reflections) and blend it in by Fresnel, standing water everywhere, puddles elsewhere;
//  - tone mapping and sRGB output (renderer settings), then film grain.

@vertex al_post
varying vec2 vUv;
void main() {
	vUv = uv;
	gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
}
@end

@fragment al_post
uniform sampler2D tScene;
uniform sampler2D tDepth;
uniform sampler2D tShadow;
uniform mat4 shadowMatrix;      // world -> shadow map uv / depth
uniform mat4 projInverse;       // camera.projectionMatrixInverse
uniform mat4 camWorld;          // camera.matrixWorld
uniform vec3 camPos;
uniform vec3 sunDir;            // unit vector toward the sun
uniform vec3 sunColor;          // sun radiance in scene units
uniform vec3 hazeColor;         // ambient light scattered by the dust, scene units
uniform vec4 sunScreen;         // xy: sun position in uv, z: 1 when in front of the camera
uniform vec2 resolution;
uniform float density;          // scattering coefficient per meter
uniform float maxDistance;      // the march stops here (meters)
uniform float distortion;       // barrel distortion strength
uniform float fringe;           // chromatic fringe strength
uniform float vignette;
uniform float flare;
uniform float grain;
uniform float time;
uniform float shafts;           // 0 turns the march off
uniform mat4 viewProj;          // projectionMatrix * matrixWorldInverse
uniform vec2 nearFar;
uniform float reflections;      // 0 turns wet-floor reflections off
uniform vec3 whiteBalance;      // per-channel gain before tone mapping
uniform vec4 basinMin;          // the drained pool: xyz min corner, w: algae strength
uniform vec3 basinMax;
uniform vec4 wetMin0;           // floors where water collects: two boxes, w = wetness
uniform vec3 wetMax0;
uniform vec4 wetMin1;
uniform vec3 wetMax1;
varying vec2 vUv;

#define STEPS 20

float ign( vec2 p ) { // interleaved gradient noise: a well spread per-pixel offset
	return fract( 52.9829189 * fract( dot( p, vec2( 0.06711056, 0.00583715 ) ) ) );
}

vec3 worldAt( vec2 uv, float depth ) {
	vec4 v = projInverse * vec4( uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0 );
	v /= v.w;
	return ( camWorld * vec4( v.xyz, 1.0 ) ).xyz;
}

float sunLit( vec3 p ) {
	vec4 s = shadowMatrix * vec4( p, 1.0 );
	if ( s.x < 0.0 || s.x > 1.0 || s.y < 0.0 || s.y > 1.0 || s.z > 1.0 ) return 1.0;
	return step( s.z - 0.0015, texture2D( tShadow, s.xy ).r );
}

float linearDepth( float d ) {
	float n = nearFar.x, f = nearFar.y;
	return 2.0 * n * f / ( f + n - ( d * 2.0 - 1.0 ) * ( f - n ) );
}

float hash12( vec2 p ) {
	vec3 p3 = fract( vec3( p.xyx ) * 0.1031 );
	p3 += dot( p3, p3.yzx + 33.33 );
	return fract( ( p3.x + p3.y ) * p3.z );
}

float valueNoise( vec2 p ) {
	vec2 i = floor( p ), f = fract( p );
	f = f * f * ( 3.0 - 2.0 * f );
	return mix( mix( hash12( i ), hash12( i + vec2( 1, 0 ) ), f.x ), mix( hash12( i + vec2( 0, 1 ) ), hash12( i + vec2( 1, 1 ) ), f.x ), f.y );
}

float puddles( vec2 xz ) {
	float n = valueNoise( xz * 0.55 ) * 0.6 + valueNoise( xz * 1.7 ) * 0.28 + valueNoise( xz * 5.1 ) * 0.12;
	return smoothstep( 0.44, 0.56, n );
}

// march the reflected ray in world space, testing each step against the depth buffer
vec4 traceReflection( vec3 p, vec3 r ) {
	float t = 0.04, stepLen = 0.12;
	vec2 hitUv = vec2( 0.0 );
	float found = 0.0;
	for ( int i = 0; i < 36; i++ ) {
		vec3 q = p + r * t;
		vec4 c = viewProj * vec4( q, 1.0 );
		if ( c.w <= 0.0 ) break;
		vec2 suv = c.xy / c.w * 0.5 + 0.5;
		if ( suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0 ) break;
		float sceneLin = linearDepth( texture2D( tDepth, suv ).r );
		if ( c.w > sceneLin && c.w - sceneLin < max( 0.25, stepLen * 2.0 ) ) {
			// refine between the last two steps
			float a = t - stepLen, b = t;
			for ( int k = 0; k < 4; k++ ) {
				float m = 0.5 * ( a + b );
				vec4 cm = viewProj * vec4( p + r * m, 1.0 );
				vec2 muv = cm.xy / cm.w * 0.5 + 0.5;
				if ( cm.w > linearDepth( texture2D( tDepth, muv ).r ) ) b = m; else a = m;
				suv = muv;
			}
			hitUv = suv;
			found = 1.0;
			break;
		}
		t += stepLen;
		stepLen *= 1.12;
	}
	vec2 e = abs( hitUv * 2.0 - 1.0 );
	found *= 1.0 - smoothstep( 0.8, 1.0, max( e.x, e.y ) );
	return vec4( hitUv, found, 0.0 );
}

float inBox( vec3 p, vec4 lo, vec3 hi ) {
	vec3 s = step( lo.xyz, p ) * step( p, hi );
	return s.x * s.y * s.z * lo.w;
}

vec3 wet( vec2 uv, vec3 color, float alpha ) {
	if ( reflections < 0.5 ) return color;
	float d = texture2D( tDepth, uv ).r;
	if ( d >= 1.0 ) return color;
	vec3 p = worldAt( uv, d );
	bool puddled = alpha < 0.499;
	float strength = puddled ? ( 0.5 - alpha ) * 4.0 : ( 1.0 - alpha ) * 2.0;
	float zone = max( inBox( p, wetMin0, wetMax0 ), inBox( p, wetMin1, wetMax1 ) );
	if ( zone > strength * 0.999 && zone > 0.0 ) { puddled = true; strength = zone; }
	if ( strength <= 0.004 ) return color;
	vec2 px = 1.0 / resolution;
	vec3 n = normalize( cross( worldAt( uv + vec2( px.x, 0.0 ), texture2D( tDepth, uv + vec2( px.x, 0.0 ) ).r ) - p,
	                           worldAt( uv + vec2( 0.0, px.y ), texture2D( tDepth, uv + vec2( 0.0, px.y ) ).r ) - p ) );
	if ( abs( n.y ) < 0.85 ) return color;
	float amount = puddled ? puddles( p.xz ) * strength : strength;
	if ( amount <= 0.0 ) return color;
	vec3 v = normalize( p - camPos );
	// a faint ripple keeps the mirror from looking like glass
	vec2 w = vec2( valueNoise( p.xz * 9.0 + time * 0.3 ), valueNoise( p.zx * 9.0 - time * 0.25 ) ) - 0.5;
	vec3 nUp = normalize( vec3( w.x * 0.03, 1.0, w.y * 0.03 ) );
	vec3 r = reflect( v, nUp );
	vec4 hit = traceReflection( p + nUp * 0.02, r );
	vec3 fallback = vec3( 0.07, 0.06, 0.05 );
	vec3 refl = mix( fallback, texture2D( tScene, hit.xy ).rgb, hit.z );
	float cosT = clamp( dot( -v, nUp ), 0.0, 1.0 );
	float fresnel = 0.02 + 0.98 * pow( 1.0 - cosT, 5.0 );
	// wet ground darkens, then mirrors
	vec3 base = puddled ? color * mix( 1.0, 0.3, amount ) : color;
	float mirror = puddled ? 0.15 + 0.85 * fresnel : fresnel;   // standing water over a dark floor reads as a mirror
	return mix( base, refl, clamp( mirror * amount, 0.0, 1.0 ) );
}

// years of standing water: algae and lime on the basin's walls, heaviest low down, in streaks
vec3 algae( vec2 uv, vec3 color ) {
	if ( basinMin.w <= 0.0 ) return color;
	float d = texture2D( tDepth, uv ).r;
	if ( d >= 1.0 ) return color;
	vec3 p = worldAt( uv, d );
	vec3 inside = step( basinMin.xyz, p ) * step( p, basinMax );
	if ( inside.x * inside.y * inside.z < 0.5 ) return color;
	float along = abs( p.x - basinMin.x ) < 0.6 || abs( p.x - basinMax.x ) < 0.6 ? p.z : p.x;
	float depth01 = clamp( ( basinMax.y - p.y ) / ( basinMax.y - basinMin.y ), 0.0, 1.0 );
	float streaks = valueNoise( vec2( along * 3.1, p.y * 0.35 ) ) * 0.6 + valueNoise( vec2( along * 11.0, p.y * 1.3 ) ) * 0.4;
	float patches = valueNoise( p.xz * 0.9 + p.y * 0.7 ) ;
	float waterline = exp( -pow( ( depth01 - 0.55 ) * 7.0, 2.0 ) ) * 0.5;   // a tide mark half way down
	float amount = clamp( ( 0.3 + depth01 * 0.6 * smoothstep( 0.2, 0.7, streaks ) + waterline * patches + 0.25 * patches ) * basinMin.w, 0.0, 1.0 );
	return color * mix( vec3( 1.0 ), vec3( 0.2, 0.27, 0.19 ), amount );
}

vec3 fog( vec2 uv, vec3 color ) {
	float depth = texture2D( tDepth, uv ).r;
	vec3 end = worldAt( uv, depth );
	vec3 dir = end - camPos;
	float dist = length( dir );
	dir /= max( dist, 1e-4 );
	float len = min( dist, maxDistance );
	float stepLen = len / float( STEPS );
	float t = ign( gl_FragCoord.xy ) * stepLen;
	float lit = 0.0;
	for ( int i = 0; i < STEPS; i++ ) {
		lit += sunLit( camPos + dir * t );
		t += stepLen;
	}
	lit /= float( STEPS );
	float g = 0.6;
	float mu = dot( dir, sunDir );
	float phase = ( 1.0 - g * g ) / ( 12.566 * pow( 1.0 + g * g - 2.0 * g * mu, 1.5 ) );
	float optical = density * len;
	float transmit = exp( -optical );
	vec3 scattered = ( sunColor * phase * lit + hazeColor ) * ( 1.0 - transmit );
	return color * transmit + scattered;
}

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
	color = wet( uv, color, center.a );
	if ( reflections > 1.5 ) color = vec3( ( 1.0 - center.a ) * 4.0 / 3.0, center.a, 0.0 ) * 0.3;   // debug: wetness
	if ( shafts > 0.5 ) color = fog( uv, color );

	if ( sunScreen.z > 0.5 && flare > 0.0 ) {
		// how much of the sun is unblocked: a few depth taps around its position
		float open = 0.0;
		for ( int i = 0; i < 5; i++ ) {
			vec2 o = vec2( float( i - 2 ) * 0.006, float( ( i * 3 ) % 5 - 2 ) * 0.006 * aspect );
			open += step( 0.99999, texture2D( tDepth, sunScreen.xy + o ).r );
		}
		open /= 5.0;
		vec2 d = ( uv - sunScreen.xy ) * vec2( aspect, 1.0 );
		float glow = exp( -length( d ) * 9.0 ) * 0.6 + exp( -length( d ) * 40.0 );
		vec2 ghostAt = ( 0.5 - sunScreen.xy ) * 1.4 + 0.5;   // a ring mirrored through the center
		float ring = length( ( uv - ghostAt ) * vec2( aspect, 1.0 ) );
		float ghost = exp( -pow( ( ring - 0.12 ) * 28.0, 2.0 ) ) * 0.15;
		color += sunColor * flare * open * ( glow + ghost * vec3( 0.6, 0.9, 1.0 ) );
	}

	color *= whiteBalance;
	color *= mix( 1.0, smoothstep( 1.25, 0.2, sqrt( r2 ) ), vignette );
	gl_FragColor = vec4( color, 1.0 );
	#include <tonemapping_fragment>
	#include <colorspace_fragment>
	float n = fract( sin( dot( gl_FragCoord.xy + fract( time * 7.13 ) * 113.0, vec2( 12.9898, 78.233 ) ) ) * 43758.5453 );
	gl_FragColor.rgb += ( n - 0.5 ) * grain;
}
@end
