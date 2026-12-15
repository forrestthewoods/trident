// afterlight example: uniforms and helpers shared by the passes of post.glsl.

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
uniform float contrast;         // display-space S-curve amount
uniform float saturation;
uniform float frame;            // 1: the lens's rounded, dark-edged frame
uniform vec3 whiteBalance;      // per-channel gain before tone mapping
uniform vec4 basinMin;          // the drained pool: xyz min corner, w: algae strength
uniform vec3 basinMax;
uniform vec4 wetMin0;           // floors where water collects: two boxes, w = wetness
uniform vec3 wetMax0;
uniform vec4 wetMin1;
uniform vec3 wetMax1;
uniform sampler2D tFog;          // fogTerms at half resolution
uniform vec2 fogTexel;
uniform sampler2D tSpecular;     // baked reflection probes: octahedral maps, 5 x 4 per level, 5 levels
uniform sampler2D tProbeCenters; // 20 x 1: probe positions (xyz)
uniform vec3 specScale;          // decoded radiance = specScale * rgb^2
uniform vec2 aoParams;           // x: radius in meters, y: strength (0 off)
uniform sampler2D tAdapted;      // 1x1: the eye's adapted average log2 luminance
uniform vec4 autoExposure;       // x: log2 luminance that keeps the base exposure, y: strength, z: max EV, w: debug
varying vec2 vUv;

#define STEPS 20
uniform float quality;           // 1: full; below 0.75: fewer shaft and occlusion samples (phones)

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
	return smoothstep( 0.50, 0.56, n );   // about a quarter of the floor: separate dark puddles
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

// Afterlight's baked reflection probes. Each is an octahedral map of the light arriving at
// its center (+y at the middle, +x to the right, +z down the image), at 5 blur levels.
vec3 probeSample( int k, vec3 dir, float level ) {
	vec3 a = abs( dir );
	vec2 o = dir.xz / ( a.x + a.y + a.z );
	if ( dir.y < 0.0 ) o = ( 1.0 - abs( o.yx ) ) * vec2( o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0 );
	vec2 uv = o * 0.5 + 0.5;
	float l = clamp( floor( level + 0.5 ), 0.0, 4.0 );
	float size = 256.0 / exp2( l );
	float y0 = l < 0.5 ? 0.0 : l < 1.5 ? 1024.0 : l < 2.5 ? 1536.0 : l < 3.5 ? 1792.0 : 1920.0;
	float col = mod( float( k ), 5.0 ), row = floor( float( k ) / 5.0 );
	vec2 texel = clamp( uv * size, 0.5, size - 0.5 ) + vec2( col, row ) * size + vec2( 0.0, y0 );
	vec3 c = texture2D( tSpecular, texel / vec2( 1280.0, 1984.0 ) ).rgb;
	return c * c * specScale;
}

// the two probes nearest to p, blended by distance
vec3 probeReflection( vec3 p, vec3 dir, float level ) {
	int k0 = 0, k1 = 0;
	float d0 = 1e9, d1 = 1e9;
	for ( int k = 0; k < 20; k++ ) {
		vec3 c = texture2D( tProbeCenters, vec2( ( float( k ) + 0.5 ) / 20.0, 0.5 ) ).xyz;
		float d = dot( c - p, c - p );
		if ( d < d0 ) { d1 = d0; k1 = k0; d0 = d; k0 = k; }
		else if ( d < d1 ) { d1 = d; k1 = k; }
	}
	float w = sqrt( d0 ) / max( sqrt( d0 ) + sqrt( d1 ), 1e-4 );   // 0 at probe 0
	return mix( probeSample( k0, dir, level ), probeSample( k1, dir, level ), w );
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
	if ( strength <= 0.004 ) return reflections > 2.5 ? vec3( 0.2, 0.0, 0.2 ) : color;
	vec2 px = 1.0 / resolution;
	vec3 n = normalize( cross( worldAt( uv + vec2( px.x, 0.0 ), texture2D( tDepth, uv + vec2( px.x, 0.0 ) ).r ) - p,
	                           worldAt( uv + vec2( 0.0, px.y ), texture2D( tDepth, uv + vec2( 0.0, px.y ) ).r ) - p ) );
	if ( abs( n.y ) < 0.85 ) return reflections > 2.5 ? vec3( 0.0, 0.0, 0.3 ) : color;
	float amount = puddled ? puddles( p.xz ) * strength : strength;
	if ( reflections > 2.5 ) return vec3( amount, zone, puddled ? 1.0 : 0.0 );
	if ( amount <= 0.0 ) return color;
	vec3 v = normalize( p - camPos );
	// a faint ripple keeps the mirror from looking like glass
	vec2 w = vec2( valueNoise( p.xz * 4.0 + time * 0.3 ), valueNoise( p.zx * 4.0 - time * 0.25 ) ) - 0.5;
	vec3 nUp = normalize( vec3( w.x * 0.015, 1.0, w.y * 0.015 ) );
	vec3 r = reflect( v, nUp );
	vec4 hit = traceReflection( p + nUp * 0.02, r );
	// where the ray leaves the screen: the baked probes, sharper for standing water
	vec3 fallback = probeReflection( p, r, puddled ? 0.0 : 1.0 + 2.0 * ( 1.0 - strength ) );
	vec3 refl = mix( fallback, texture2D( tScene, hit.xy ).rgb, hit.z );
	float cosT = clamp( dot( -v, nUp ), 0.0, 1.0 );
	float fresnel = 0.02 + 0.98 * pow( 1.0 - cosT, 5.0 );
	// wet ground darkens, then mirrors
	vec3 base = puddled ? color * mix( 1.0, 0.2, amount ) : color;
	float mirror = puddled ? 0.4 + 0.6 * fresnel : fresnel;   // standing water over a dark floor reads as a mirror
	return mix( base, refl, clamp( mirror * amount, 0.0, 1.0 ) );
}

// The drained pool: small enamel tiles (grout lines and per-tile variation, in world space),
// then years of algae and lime, heaviest low down, in streaks, with a tide mark half way.
vec3 algae( vec2 uv, vec3 color ) {
	if ( basinMin.w <= 0.0 ) return color;
	float d = texture2D( tDepth, uv ).r;
	if ( d >= 1.0 ) return color;
	vec3 p = worldAt( uv, d );
	vec3 inside = step( basinMin.xyz, p ) * step( p, basinMax );
	if ( inside.x * inside.y * inside.z < 0.5 ) return color;
	// the normal from the neighbours on the same surface: of each pair, the nearer in depth
	vec2 e = fogTexel * 0.5;   // one full-resolution pixel
	vec3 px0 = worldAt( uv - vec2( e.x, 0.0 ), texture2D( tDepth, uv - vec2( e.x, 0.0 ) ).r );
	vec3 px1 = worldAt( uv + vec2( e.x, 0.0 ), texture2D( tDepth, uv + vec2( e.x, 0.0 ) ).r );
	vec3 py0 = worldAt( uv - vec2( 0.0, e.y ), texture2D( tDepth, uv - vec2( 0.0, e.y ) ).r );
	vec3 py1 = worldAt( uv + vec2( 0.0, e.y ), texture2D( tDepth, uv + vec2( 0.0, e.y ) ).r );
	vec3 dx = dot( p - px0, p - px0 ) < dot( px1 - p, px1 - p ) ? p - px0 : px1 - p;
	vec3 dy = dot( p - py0, p - py0 ) < dot( py1 - p, py1 - p ) ? p - py0 : py1 - p;
	vec3 n = normalize( cross( dx, dy ) );
	float dist = length( p - camPos );
	vec3 an = abs( n );
	// tile coordinates on the plane the surface faces
	vec2 tc = an.y > 0.7 ? p.xz : ( an.x > an.z ? p.zy : p.xy );
	float along = an.x > an.z ? p.z : p.x;
	tc /= 0.125;   // 12.5 cm tiles
	vec2 cell = floor( tc );
	vec2 f = abs( fract( tc ) - 0.5 );
	vec2 fw = max( fwidth( tc ), vec2( 1e-4 ) );
	vec2 line = smoothstep( vec2( 0.45 ) - fw, vec2( 0.45 ), f );   // grout: 10% of a tile
	float grout = max( line.x, line.y );
	float fade = clamp( 1.0 - max( fw.x, fw.y ) * 1.5, 0.0, 1.0 );   // far away the lines average out
	float tileVar = hash12( cell + floor( p.y * 0.01 ) ) - 0.5;
	vec3 tiles = vec3( 1.0 + tileVar * 0.18, 1.0 + tileVar * 0.12, 1.0 + tileVar * 0.06 + ( hash12( cell * 1.7 ) > 0.92 ? 0.12 : 0.0 ) );
	color *= mix( vec3( 1.0 ), tiles * mix( 1.0, 0.45, grout ), fade );
	float depth01 = clamp( ( basinMax.y - p.y ) / ( basinMax.y - basinMin.y ), 0.0, 1.0 );
	float streaks = valueNoise( vec2( along * 3.1, p.y * 0.35 ) ) * 0.6 + valueNoise( vec2( along * 11.0, p.y * 1.3 ) ) * 0.4;
	float patches = valueNoise( p.xz * 0.9 + p.y * 0.7 );
	float waterline = exp( -pow( ( depth01 - 0.55 ) * 7.0, 2.0 ) ) * 0.5;
	float amount = clamp( ( 0.3 + depth01 * 0.6 * smoothstep( 0.2, 0.7, streaks ) + waterline * patches + 0.25 * patches ) * basinMin.w, 0.0, 1.0 );
	if ( an.y > 0.7 ) amount *= 0.5;   // the floor was scrubbed by the last of the water
	return color * mix( vec3( 1.0 ), vec3( 0.2, 0.27, 0.19 ), amount );
}

// in-scattered sun and haze along the view ray (rgb) and the ray's transmittance (a)
vec4 fogTerms( vec2 uv ) {
	float depth = texture2D( tDepth, uv ).r;
	vec3 end = worldAt( uv, depth );
	vec3 dir = end - camPos;
	float dist = length( dir );
	dir /= max( dist, 1e-4 );
	float len = min( dist, maxDistance );
	int steps = quality < 0.75 ? 12 : STEPS;
	float stepLen = len / float( steps );
	float t = ign( gl_FragCoord.xy ) * stepLen;
	float lit = 0.0;
	for ( int i = 0; i < STEPS; i++ ) {
		if ( i >= steps ) break;
		lit += sunLit( camPos + dir * t );
		t += stepLen;
	}
	lit /= float( steps );
	float g = 0.6;
	float mu = dot( dir, sunDir );
	float phase = ( 1.0 - g * g ) / ( 12.566 * pow( 1.0 + g * g - 2.0 * g * mu, 1.5 ) );
	float transmit = exp( -density * len );
	return vec4( ( sunColor * phase * lit + hazeColor ) * ( 1.0 - transmit ), transmit );
}

// Ambient occlusion from the depth buffer: points on a small hemisphere above the surface are
// projected to the screen; those behind the visible depth (and not too far behind) are blocked.
// Sunlit pixels keep most of their light, since occlusion only darkens the sky and bounce light.
float ambientOcclusion( vec2 uv ) {
	if ( aoParams.y <= 0.0 ) return 1.0;
	float depth = texture2D( tDepth, uv ).r;
	if ( depth >= 0.99999 ) return 1.0;
	vec3 p = worldAt( uv, depth );
	// the normal from the neighbours on the same surface: of each pair, the nearer in depth
	vec2 e = fogTexel * 0.5;   // one full-resolution pixel
	vec3 px0 = worldAt( uv - vec2( fogTexel.x, 0.0 ), texture2D( tDepth, uv - vec2( fogTexel.x, 0.0 ) ).r );
	vec3 px1 = worldAt( uv + vec2( fogTexel.x, 0.0 ), texture2D( tDepth, uv + vec2( fogTexel.x, 0.0 ) ).r );
	vec3 py0 = worldAt( uv - vec2( 0.0, fogTexel.y ), texture2D( tDepth, uv - vec2( 0.0, fogTexel.y ) ).r );
	vec3 py1 = worldAt( uv + vec2( 0.0, fogTexel.y ), texture2D( tDepth, uv + vec2( 0.0, fogTexel.y ) ).r );
	vec3 dx = dot( p - px0, p - px0 ) < dot( px1 - p, px1 - p ) ? p - px0 : px1 - p;
	vec3 dy = dot( p - py0, p - py0 ) < dot( py1 - p, py1 - p ) ? p - py0 : py1 - p;
	vec3 n = normalize( cross( dx, dy ) );
	float dist = length( p - camPos );
	if ( dot( n, camPos - p ) < 0.0 ) n = -n;
	// a tangent frame turned by a per-pixel angle, so the few samples cover the hemisphere
	float a = ign( gl_FragCoord.xy ) * 6.2832;
	vec3 t0 = normalize( abs( n.y ) < 0.9 ? cross( n, vec3( 0.0, 1.0, 0.0 ) ) : cross( n, vec3( 1.0, 0.0, 0.0 ) ) );
	vec3 b0 = cross( n, t0 );
	vec3 t = t0 * cos( a ) + b0 * sin( a ), b = cross( n, t );
	float blocked = 0.0;
	int samples = quality < 0.75 ? 6 : 10;
	for ( int i = 0; i < 10; i++ ) {
		if ( i >= samples ) break;
		float fi = float( i );
		float ang = fi * 2.39996;               // golden angle
		float rr = sqrt( ( fi + 0.5 ) / float( samples ) );  // spread over the disk
		float h = 1.0 - rr * rr;                 // cosine-weighted height
		vec3 d = ( t * cos( ang ) * rr + b * sin( ang ) * rr + n * sqrt( h ) ) * aoParams.x * ( 0.3 + 0.7 * fract( fi * 0.618 + ign( gl_FragCoord.yx ) ) );
		vec4 c = viewProj * vec4( p + d + n * ( 0.02 + 0.004 * dist ), 1.0 );
		vec2 suv = c.xy / c.w * 0.5 + 0.5;
		float scene = linearDepth( texture2D( tDepth, suv ).r );
		float behind = c.w - scene;
		blocked += step( 0.02 + 0.006 * dist, behind ) * ( 1.0 - smoothstep( aoParams.x, aoParams.x * 2.5, behind ) );
	}
	float ao = 1.0 - blocked / float( samples );
	ao = mix( 1.0, ao * ao, aoParams.y );
	return mix( ao, 1.0, 0.6 * sunLit( p + n * 0.03 ) );
}
