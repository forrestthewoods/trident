// tri_shaders.glsl -- trident's built-in material shaders, in sokol-shdc's annotated GLSL.
//
// Compile with tools/compile_shaders.sh, which writes tri_shaders.glsl.h next to this file.
// The generated header is committed, so building trident does not need sokol-shdc.
//
// The shading math is adapted from three.js's ShaderChunk library (MIT License,
// Copyright 2010-2026 three.js authors): BRDFs (common, bsdfs, lights_*_pars_fragment),
// light attenuation (lights_pars_begin), PCF shadows (shadowmap_pars_fragment),
// skinning (skinning_*), normal maps (normal_fragment_maps), tone mapping
// (tonemapping_pars_fragment), fog and color-space conversion.
//
// One vertex shader, built three ways (plain, instanced, skinned), is paired with one
// fragment shader per material type. Optional features (maps, vertex colors, fog, tone
// mapping...) are switched by uniforms rather than #defines, which keeps the number of
// precompiled programs small. Lighting happens in view space, like three.js.

//==============================================================================
// Vertex stage
//==============================================================================

@block vs_main
layout(binding=0) uniform vs_params {
    mat4 modelMatrix;
    mat4 modelViewMatrix;
    mat4 projectionMatrix;
    mat4 viewMatrix;
    mat4 normalMatrix;       // upper-left 3x3: view-space normal matrix
    mat4 bindMatrix;
    mat4 bindMatrixInverse;
    vec4 vsFlags;            // x: vertex colors, y: instance colors
};

layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=3) in vec4 color;
// uv1 takes the first location after each variant's attributes (sokol wants them contiguous)
// irradiance (trident extension): optional baked per-vertex irradiance, added to the
// indirect diffuse light like a light map. Unset attributes read zeros.
#if defined(USE_INSTANCING)
layout(location=9) in vec2 uv1;
layout(location=10) in vec3 irradiance;
#elif defined(USE_SKINNING)
layout(location=6) in vec2 uv1;
layout(location=7) in vec3 irradiance;
#else
layout(location=4) in vec2 uv1;
layout(location=5) in vec3 irradiance;
#endif

#ifdef USE_INSTANCING
layout(location=4) in vec4 instanceMatrix0;
layout(location=5) in vec4 instanceMatrix1;
layout(location=6) in vec4 instanceMatrix2;
layout(location=7) in vec4 instanceMatrix3;
layout(location=8) in vec3 instanceColor;
#endif

#ifdef USE_SKINNING
layout(location=4) in vec4 skinIndex;
layout(location=5) in vec4 skinWeight;
@image_sample_type boneTexture unfilterable_float
layout(binding=10) uniform texture2D boneTexture;
@sampler_type boneSampler nonfiltering
layout(binding=9) uniform sampler boneSampler;

mat4 getBoneMatrix(float i) {
    int size = textureSize(sampler2D(boneTexture, boneSampler), 0).x;
    int j = int(i) * 4;
    int x = j % size;
    int y = j / size;
    vec4 v1 = texelFetch(sampler2D(boneTexture, boneSampler), ivec2(x, y), 0);
    vec4 v2 = texelFetch(sampler2D(boneTexture, boneSampler), ivec2(x + 1, y), 0);
    vec4 v3 = texelFetch(sampler2D(boneTexture, boneSampler), ivec2(x + 2, y), 0);
    vec4 v4 = texelFetch(sampler2D(boneTexture, boneSampler), ivec2(x + 3, y), 0);
    return mat4(v1, v2, v3, v4);
}
#endif

out vec3 vNormal;
out vec3 vViewPosition;
out vec2 vUv;
out vec2 vUv1;
out vec3 vIrradiance;
out vec4 vColor;
out vec3 vWorldPosition;

void main() {
    vec3 objectNormal = normal;
    vec3 transformed = position;

    vColor = vsFlags.x > 0.5 ? color : vec4(1.0);

#ifdef USE_SKINNING
    mat4 boneMatX = getBoneMatrix(skinIndex.x);
    mat4 boneMatY = getBoneMatrix(skinIndex.y);
    mat4 boneMatZ = getBoneMatrix(skinIndex.z);
    mat4 boneMatW = getBoneMatrix(skinIndex.w);
    mat4 skinMatrix = boneMatX * skinWeight.x + boneMatY * skinWeight.y +
                      boneMatZ * skinWeight.z + boneMatW * skinWeight.w;
    skinMatrix = bindMatrixInverse * skinMatrix * bindMatrix;
    objectNormal = vec4(skinMatrix * vec4(objectNormal, 0.0)).xyz;
    vec4 skinVertex = bindMatrix * vec4(transformed, 1.0);
    vec4 skinned = boneMatX * skinVertex * skinWeight.x + boneMatY * skinVertex * skinWeight.y +
                   boneMatZ * skinVertex * skinWeight.z + boneMatW * skinVertex * skinWeight.w;
    transformed = (bindMatrixInverse * skinned).xyz;
#endif

#ifdef USE_INSTANCING
    mat4 instanceMatrix = mat4(instanceMatrix0, instanceMatrix1, instanceMatrix2, instanceMatrix3);
    mat3 im = mat3(instanceMatrix);
    objectNormal /= vec3(dot(im[0], im[0]), dot(im[1], im[1]), dot(im[2], im[2]));
    objectNormal = im * objectNormal;
    transformed = (instanceMatrix * vec4(transformed, 1.0)).xyz;
    if (vsFlags.y > 0.5) vColor.rgb *= instanceColor;
#endif

    vec4 worldPosition = modelMatrix * vec4(transformed, 1.0);
    vec4 mvPosition = modelViewMatrix * vec4(transformed, 1.0);
    vViewPosition = -mvPosition.xyz;
    vWorldPosition = worldPosition.xyz;
    vNormal = mat3(normalMatrix) * objectNormal;
    vUv = uv;
    vUv1 = uv1;
    vIrradiance = irradiance;
    gl_Position = projectionMatrix * mvPosition;
}
@end

// three.js projection matrices produce GL clip space (z in -w..w). D3D11 and Metal
// want 0..w, so SPIRV-Cross remaps it in the generated HLSL and MSL.
@vs vs_std
@hlsl_options fixup_clipspace
@msl_options fixup_clipspace
@include_block vs_main
@end

@vs vs_inst
@hlsl_options fixup_clipspace
@msl_options fixup_clipspace
#define USE_INSTANCING
@include_block vs_main
@end

@vs vs_skin
@hlsl_options fixup_clipspace
@msl_options fixup_clipspace
#define USE_SKINNING
@include_block vs_main
@end

//==============================================================================
// Fragment stage: shared code
//==============================================================================

@block fs_common
#define PI 3.141592653589793
#define PI2 6.283185307179586
#define RECIPROCAL_PI 0.3183098861837907
#define EPSILON 1e-6
#define MAX_DIR_LIGHTS 4
#define MAX_POINT_LIGHTS 4
#define MAX_SPOT_LIGHTS 4
#define MAX_SHADOWS 2

float saturate1(float a) { return clamp(a, 0.0, 1.0); }
vec3 saturate3(vec3 a) { return clamp(a, 0.0, 1.0); }
float pow2(float x) { return x * x; }

layout(binding=1) uniform fs_material {
    vec4 diffuse;        // rgb: color (linear), a: opacity
    vec4 emissive;       // rgb: emissive * emissiveIntensity
    vec4 specular;       // rgb: Phong specular, a: shininess
    vec4 pbr;            // x: roughness, y: metalness, z: aoMapIntensity, w: envMapIntensity
    vec4 maps0;          // x: map, y: normalMap, z: roughnessMap, w: metalnessMap (1 = present)
    vec4 maps1;          // x: aoMap, y: emissiveMap, z: envMap, w: alphaTest
    vec4 shading;        // xy: normalScale, z: flatShading, w: side (0 front, 1 back, 2 double)
    vec4 output0;        // x: vertexColors + 2 * opaque, y: toneMapping, z: toneMappingExposure, w: sRGB output
    vec4 fogColor;       // rgb: color (output space), a: fog type (0 none, 1 linear, 2 exp2)
    vec4 fogParams;      // x: near, y: far, z: density, w: envMap max mip
    vec4 lightMapParams; // x: lightMap present, y: lightMapIntensity
    // per map (map, normalMap, roughnessMap, metalnessMap, aoMap, emissiveMap, lightMap):
    // two rows of texture.matrix; row 0 .w is texture.channel (0 uv, 1 uv1)
    vec4 uvTransform[14];
};

layout(binding=2) uniform fs_lights {
    mat4 viewMatrixInverse;                       // camera.matrixWorld
    vec4 ambientLightColor;
    vec4 hemiSkyColor;                            // a: 1 if a hemisphere light is present
    vec4 hemiGroundColor;
    vec4 hemiDirection;                           // view space
    vec4 lightCounts;                             // x: dir, y: point, z: spot
    vec4 dirDirection[MAX_DIR_LIGHTS];            // view space, towards the light
    vec4 dirColor[MAX_DIR_LIGHTS];                // a: shadow index or -1
    vec4 pointPosition[MAX_POINT_LIGHTS];         // view space
    vec4 pointColor[MAX_POINT_LIGHTS];
    vec4 pointParams[MAX_POINT_LIGHTS];           // x: distance, y: decay
    vec4 spotPosition[MAX_SPOT_LIGHTS];           // view space
    vec4 spotDirection[MAX_SPOT_LIGHTS];          // view space, towards the light
    vec4 spotColor[MAX_SPOT_LIGHTS];              // a: shadow index or -1
    vec4 spotParams[MAX_SPOT_LIGHTS];             // x: distance, y: decay, z: coneCos, w: penumbraCos
    mat4 shadowMatrix[MAX_SHADOWS];               // world -> shadow map uv/depth
    vec4 shadowParams[MAX_SHADOWS];               // x: bias, y: normalBias, z: radius, w: mapSize
    vec4 shadowParams2[MAX_SHADOWS];              // x: intensity, y: 1 VSM, 2 PCSS
    vec4 pcssParams[MAX_SHADOWS];                 // x: penumbra scale, y: max radius (uv), z: 1 perspective, w: 1 / near
    vec4 pcssParams2[MAX_SHADOWS];                // x: near, y: far
    vec4 probesMin;                               // LightProbeGrid bounds; w: 1 when a grid is present
    vec4 probesMax;
    vec4 probesResolution;                        // probes along x, y, z
};

layout(binding=0) uniform texture2D map;
layout(binding=1) uniform texture2D normalMap;
layout(binding=2) uniform texture2D roughnessMap;
layout(binding=3) uniform texture2D metalnessMap;
layout(binding=4) uniform texture2D aoMap;
layout(binding=5) uniform texture2D emissiveMap;
layout(binding=6) uniform textureCube envMap;
layout(binding=7) uniform texture2D dfgLUT;
@image_sample_type shadowMap0 depth
layout(binding=8) uniform texture2D shadowMap0;
@image_sample_type shadowMap1 depth
layout(binding=9) uniform texture2D shadowMap1;
// VSMShadowMap: blurred (mean, std dev) maps
layout(binding=11) uniform texture2D shadowVSM0;
layout(binding=12) uniform texture2D shadowVSM1;
layout(binding=13) uniform texture2D lightMap;
layout(binding=14) uniform texture3D probesSH;

layout(binding=0) uniform sampler mapSampler;
layout(binding=1) uniform sampler normalMapSampler;
layout(binding=2) uniform sampler roughnessMapSampler;
layout(binding=3) uniform sampler metalnessMapSampler;
layout(binding=4) uniform sampler aoMapSampler;
layout(binding=5) uniform sampler emissiveMapSampler;
layout(binding=6) uniform sampler envMapSampler;
layout(binding=7) uniform sampler dfgSampler;
@sampler_type shadowSampler comparison
layout(binding=8) uniform sampler shadowSampler;
layout(binding=10) uniform sampler vsmSampler;
layout(binding=11) uniform sampler lightMapSampler;
@sampler_type shadowRawSampler nonfiltering
layout(binding=12) uniform sampler shadowRawSampler;
layout(binding=13) uniform sampler probesSampler;

in vec3 vNormal;
in vec3 vViewPosition;
in vec2 vUv;
in vec2 vUv1;
in vec3 vIrradiance;
in vec4 vColor;
in vec3 vWorldPosition;

out vec4 frag_color;

// ---- BRDFs ------------------------------------------------------------------

vec3 BRDF_Lambert(vec3 diffuseColor) {
    return RECIPROCAL_PI * diffuseColor;
}

vec3 F_Schlick(vec3 f0, float f90, float dotVH) {
    float fresnel = exp2((-5.55473 * dotVH - 6.98316) * dotVH);
    return f0 * (1.0 - fresnel) + (f90 * fresnel);
}

float D_BlinnPhong(float shininess, float dotNH) {
    return RECIPROCAL_PI * (shininess * 0.5 + 1.0) * pow(dotNH, shininess);
}

vec3 BRDF_BlinnPhong(vec3 lightDir, vec3 viewDir, vec3 normal, vec3 specularColor, float shininess) {
    vec3 halfDir = normalize(lightDir + viewDir);
    float dotNH = saturate1(dot(normal, halfDir));
    float dotVH = saturate1(dot(viewDir, halfDir));
    vec3 F = F_Schlick(specularColor, 1.0, dotVH);
    float G = 0.25;  // G_BlinnPhong_Implicit
    float D = D_BlinnPhong(shininess, dotNH);
    return F * (G * D);
}

float V_GGX_SmithCorrelated(float alpha, float dotNL, float dotNV) {
    float a2 = pow2(alpha);
    float gv = dotNL * sqrt(a2 + (1.0 - a2) * pow2(dotNV));
    float gl = dotNV * sqrt(a2 + (1.0 - a2) * pow2(dotNL));
    return 0.5 / max(gv + gl, EPSILON);
}

float D_GGX(float alpha, float dotNH) {
    float a2 = pow2(alpha);
    float denom = pow2(dotNH) * (a2 - 1.0) + 1.0;
    return RECIPROCAL_PI * a2 / pow2(denom);
}

vec3 BRDF_GGX(vec3 lightDir, vec3 viewDir, vec3 normal, vec3 f0, float f90, float roughness) {
    float r = max(roughness, 0.045);
    float alpha = pow2(r);
    vec3 halfDir = normalize(lightDir + viewDir);
    float dotNL = saturate1(dot(normal, lightDir));
    float dotNV = saturate1(dot(normal, viewDir));
    float dotNH = saturate1(dot(normal, halfDir));
    float dotVH = saturate1(dot(viewDir, halfDir));
    vec3 F = F_Schlick(f0, f90, dotVH);
    float V = V_GGX_SmithCorrelated(alpha, dotNL, dotNV);
    float D = D_GGX(alpha, dotNH);
    return F * (V * D);
}

void computeMultiscattering(vec2 fab, vec3 specularColor, float specularF90, inout vec3 singleScatter, inout vec3 multiScatter) {
    vec3 FssEss = specularColor * fab.x + specularF90 * fab.y;
    float Ess = fab.x + fab.y;
    float Ems = 1.0 - Ess;
    vec3 Favg = specularColor + (1.0 - specularColor) * 0.047619;
    vec3 Fms = FssEss * Favg / (1.0 - Ems * Favg);
    singleScatter += FssEss;
    multiScatter += Fms * Ems;
}

float computeSpecularOcclusion(float dotNV, float ambientOcclusion, float roughness) {
    return saturate1(pow(dotNV + ambientOcclusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + ambientOcclusion);
}

float getDistanceAttenuation(float lightDistance, float cutoffDistance, float decayExponent) {
    float distanceFalloff = 1.0 / max(pow(lightDistance, decayExponent), 0.01);
    if (cutoffDistance > 0.0) {
        float r = saturate1(1.0 - pow(lightDistance / cutoffDistance, 4.0));
        distanceFalloff *= r * r;
    }
    return distanceFalloff;
}

// ---- shadows ------------------------------------------------------------------

float interleavedGradientNoise(vec2 position) {
    return fract(52.9829189 * fract(dot(position, vec2(0.06711056, 0.00583715))));
}

vec2 vogelDiskSample(int sampleIndex, int samplesCount, float phi) {
    const float goldenAngle = 2.399963229728653;
    float r = sqrt((float(sampleIndex) + 0.5) / float(samplesCount));
    float theta = float(sampleIndex) * goldenAngle + phi;
    return vec2(cos(theta), sin(theta)) * r;
}

// Render targets use the GL layout on every backend (the renderer flips rendering into
// targets on D3D11 and Metal), so no per-backend flip is needed when sampling them.
float sampleShadowMap(int index, vec3 coord) {
    if (index == 0) return texture(sampler2DShadow(shadowMap0, shadowSampler), coord);
    return texture(sampler2DShadow(shadowMap1, shadowSampler), coord);
}

vec2 sampleVSM(int index, vec2 uv) {
    if (index == 0) return texture(sampler2D(shadowVSM0, vsmSampler), uv).rg;
    return texture(sampler2D(shadowVSM1, vsmSampler), uv).rg;
}

// PCSS: raw depth reads for the blocker search (nearest, no comparison)
float sampleBlockerDepth(int index, vec2 uv) {
    if (index == 0) return texture(sampler2D(shadowMap0, shadowRawSampler), uv).r;
    return texture(sampler2D(shadowMap1, shadowRawSampler), uv).r;
}

float shadowLinearDepth(int index, float d) {
    // perspective depth (GL, 0..1) -> view distance
    float n = pcssParams2[index].x, f = pcssParams2[index].y;
    return n * f / (f - d * (f - n));
}

float getShadowPCSS(int index, vec3 coord) {
    vec4 pc = pcssParams[index];
    float texel = 1.0 / shadowParams[index].w;
    float phi = interleavedGradientNoise(gl_FragCoord.xy) * PI2;
    // 1. blocker search over the largest possible penumbra
    float blockerSum = 0.0;
    float blockers = 0.0;
    for (int i = 0; i < 16; i++) {
        vec2 uv = coord.xy + vogelDiskSample(i, 16, phi) * pc.y;
        float d = sampleBlockerDepth(index, uv);
        if (d < coord.z) { blockerSum += d; blockers += 1.0; }
    }
    if (blockers < 0.5) return 1.0;
    float blocker = blockerSum / blockers;
    // 2. penumbra width from similar triangles (light, blocker, receiver)
    float penumbra;
    if (pc.z > 0.5) {
        float zR = shadowLinearDepth(index, coord.z);
        float zB = shadowLinearDepth(index, blocker);
        penumbra = pc.x * (zR - zB) / (zB * zR);
    } else {
        penumbra = pc.x * (coord.z - blocker);
    }
    float radius = clamp(penumbra, texel, pc.y);
    // 3. percentage-closer filter of that size
    float sum = 0.0;
    for (int i = 0; i < 16; i++) {
        sum += sampleShadowMap(index, vec3(coord.xy + vogelDiskSample(i, 16, phi + 1.7) * radius, coord.z));
    }
    return sum / 16.0;
}

float getShadow(int index, vec3 worldNormal) {
    vec4 params = shadowParams[index];
    vec4 shadowCoord = shadowMatrix[index] * vec4(vWorldPosition + worldNormal * params.y, 1.0);
    shadowCoord.xyz /= shadowCoord.w;
    shadowCoord.z += params.x;
    float shadow = 1.0;
    bool inFrustum = shadowCoord.x >= 0.0 && shadowCoord.x <= 1.0 && shadowCoord.y >= 0.0 && shadowCoord.y <= 1.0;
    if (inFrustum && shadowCoord.z <= 1.0 && shadowParams2[index].y > 1.5) {
        shadow = getShadowPCSS(index, shadowCoord.xyz);
    } else if (inFrustum && shadowCoord.z <= 1.0 && shadowParams2[index].y > 0.5) {
        // VSMShadowMap: Chebyshev upper bound on the blurred depth distribution
        vec2 distribution = sampleVSM(index, shadowCoord.xy);
        float mean = distribution.x;
        float variance = distribution.y * distribution.y;
        float hard_shadow = step(shadowCoord.z, mean);
        if (hard_shadow == 1.0) {
            shadow = 1.0;
        } else {
            variance = max(variance, 0.0000001);
            float d = shadowCoord.z - mean;
            float p_max = variance / (variance + d * d);
            p_max = clamp((p_max - 0.3) / 0.65, 0.0, 1.0);   // reduce light bleeding
            shadow = max(hard_shadow, p_max);
        }
    } else if (inFrustum && shadowCoord.z <= 1.0) {
        vec2 radius = params.z * vec2(1.0 / params.w);
        float phi = interleavedGradientNoise(gl_FragCoord.xy) * PI2;
        shadow = (
            sampleShadowMap(index, vec3(shadowCoord.xy + vogelDiskSample(0, 5, phi) * radius, shadowCoord.z)) +
            sampleShadowMap(index, vec3(shadowCoord.xy + vogelDiskSample(1, 5, phi) * radius, shadowCoord.z)) +
            sampleShadowMap(index, vec3(shadowCoord.xy + vogelDiskSample(2, 5, phi) * radius, shadowCoord.z)) +
            sampleShadowMap(index, vec3(shadowCoord.xy + vogelDiskSample(3, 5, phi) * radius, shadowCoord.z)) +
            sampleShadowMap(index, vec3(shadowCoord.xy + vogelDiskSample(4, 5, phi) * radius, shadowCoord.z))
        ) * 0.2;
    }
    return mix(1.0, shadow, shadowParams2[index].x);
}

// ---- color output ---------------------------------------------------------------

vec3 sRGBTransferOETF(vec3 value) {
    return mix(pow(value, vec3(0.41666)) * 1.055 - vec3(0.055), value * 12.92,
               vec3(lessThanEqual(value, vec3(0.0031308))));
}

vec3 RRTAndODTFit(vec3 v) {
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

vec3 toneMap(vec3 color, float type, float exposure) {
    if (type < 0.5) return color;                     // NoToneMapping
    if (type < 1.5) return saturate3(exposure * color); // LinearToneMapping
    if (type < 2.5) {                                 // ReinhardToneMapping
        color *= exposure;
        return saturate3(color / (vec3(1.0) + color));
    }
    if (type < 3.5) {                                 // CineonToneMapping
        color *= exposure;
        color = max(vec3(0.0), color - 0.004);
        return pow((color * (6.2 * color + 0.5)) / (color * (6.2 * color + 1.7) + 0.06), vec3(2.2));
    }
    if (type < 4.5) {                                 // ACESFilmicToneMapping
        const mat3 ACESInputMat = mat3(vec3(0.59719, 0.07600, 0.02840), vec3(0.35458, 0.90834, 0.13383), vec3(0.04823, 0.01566, 0.83777));
        const mat3 ACESOutputMat = mat3(vec3(1.60475, -0.10208, -0.00327), vec3(-0.53108, 1.10813, -0.07276), vec3(-0.07367, -0.00605, 1.07602));
        color *= exposure / 0.6;
        color = ACESInputMat * color;
        color = RRTAndODTFit(color);
        color = ACESOutputMat * color;
        return saturate3(color);
    }
    if (type < 5.5) {                                 // AgXToneMapping
        const mat3 LINEAR_REC2020_TO_LINEAR_SRGB = mat3(vec3(1.6605, -0.1246, -0.0182), vec3(-0.5876, 1.1329, -0.1006), vec3(-0.0728, -0.0083, 1.1187));
        const mat3 LINEAR_SRGB_TO_LINEAR_REC2020 = mat3(vec3(0.6274, 0.0691, 0.0164), vec3(0.3293, 0.9195, 0.0880), vec3(0.0433, 0.0113, 0.8956));
        const mat3 AgXInsetMatrix = mat3(vec3(0.856627153315983, 0.137318972929847, 0.11189821299995), vec3(0.0951212405381588, 0.761241990602591, 0.0767994186031903), vec3(0.0482516061458583, 0.101439036467562, 0.811302368396859));
        const mat3 AgXOutsetMatrix = mat3(vec3(1.1271005818144368, -0.1413297634984383, -0.14132976349843826), vec3(-0.11060664309660323, 1.157823702216272, -0.11060664309660294), vec3(-0.016493938717834573, -0.016493938717834257, 1.2519364065950405));
        const float AgxMinEv = -12.47393;
        const float AgxMaxEv = 4.026069;
        color *= exposure;
        color = LINEAR_SRGB_TO_LINEAR_REC2020 * color;
        color = AgXInsetMatrix * color;
        color = max(color, 1e-10);
        color = log2(color);
        color = (color - AgxMinEv) / (AgxMaxEv - AgxMinEv);
        color = clamp(color, 0.0, 1.0);
        vec3 x2 = color * color;
        vec3 x4 = x2 * x2;
        color = 15.5 * x4 * x2 - 40.14 * x4 * color + 31.96 * x4 - 6.868 * x2 * color + 0.4298 * x2 + 0.1191 * color - 0.00232;
        color = AgXOutsetMatrix * color;
        color = pow(max(vec3(0.0), color), vec3(2.2));
        color = LINEAR_REC2020_TO_LINEAR_SRGB * color;
        return clamp(color, 0.0, 1.0);
    }
    // NeutralToneMapping
    const float StartCompression = 0.8 - 0.04;
    const float Desaturation = 0.15;
    color *= exposure;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < StartCompression) return color;
    float d = 1.0 - StartCompression;
    float newPeak = 1.0 - d * d / (peak + d - StartCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (Desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3(newPeak), g);
}

// tonemapping_fragment, colorspace_fragment and fog_fragment, in three.js's order
vec4 finalizeColor(vec4 color) {
    if (output0.x > 1.5) color.a = 1.0;   // three.js opaque_fragment
    color.rgb = toneMap(color.rgb, output0.y, output0.z);
    if (output0.w > 0.5) color.rgb = sRGBTransferOETF(color.rgb);
    if (fogColor.a > 0.5) {
        float fogDepth = vViewPosition.z;
        float fogFactor = fogColor.a < 1.5 ? smoothstep(fogParams.x, fogParams.y, fogDepth)
                                            : 1.0 - exp(-fogParams.z * fogParams.z * fogDepth * fogDepth);
        color.rgb = mix(color.rgb, fogColor.rgb, fogFactor);
    }
    return color;
}

// ---- inputs ------------------------------------------------------------------------

// uv_vertex: (mapTransform * vec3(MAP_UV, 1)).xy, done per fragment (the transform is affine,
// so this equals the interpolated vertex result)
#define UV_MAP 0
#define UV_NORMAL 1
#define UV_ROUGHNESS 2
#define UV_METALNESS 3
#define UV_AO 4
#define UV_EMISSIVE 5
#define UV_LIGHT 6
vec2 mapUv(int i) {
    vec4 r0 = uvTransform[i * 2];
    vec4 r1 = uvTransform[i * 2 + 1];
    vec3 base = vec3(r0.w > 0.5 ? vUv1 : vUv, 1.0);
    return vec2(dot(r0.xyz, base), dot(r1.xyz, base));
}

// lightmap_pars_fragment: baked irradiance
vec3 getLightMapIrradiance() {
    if (lightMapParams.x < 0.5) return vIrradiance;
    return vIrradiance + texture(sampler2D(lightMap, lightMapSampler), mapUv(UV_LIGHT)).rgb * lightMapParams.y;
}

vec4 getDiffuseColor() {
    vec4 diffuseColor = diffuse;
    if (maps0.x > 0.5) diffuseColor *= texture(sampler2D(map, mapSampler), mapUv(UV_MAP));
    if (mod(output0.x, 2.0) > 0.5) diffuseColor *= vColor;
    else diffuseColor.rgb *= vColor.rgb; // instance colors arrive through vColor too
    if (maps1.w > 0.0 && diffuseColor.a < maps1.w) discard;
    return diffuseColor;
}

// getTangentFrame from normal_fragment_maps: tangent frame from screen-space derivatives
mat3 getTangentFrame(vec3 eye_pos, vec3 surf_norm, vec2 uv) {
    vec3 q0 = dFdx(eye_pos.xyz);
    vec3 q1 = dFdy(eye_pos.xyz);
    vec2 st0 = dFdx(uv.st);
    vec2 st1 = dFdy(uv.st);
    vec3 N = surf_norm;
    vec3 q1perp = cross(q1, N);
    vec3 q0perp = cross(N, q0);
    vec3 T = q1perp * st0.x + q0perp * st1.x;
    vec3 B = q1perp * st0.y + q0perp * st1.y;
    float det = max(dot(T, T), dot(B, B));
    float scale = (det == 0.0) ? 0.0 : inversesqrt(det);
    return mat3(T * scale, B * scale, N);
}

// normal_fragment_begin + normal_fragment_maps. Returns the shading normal, and the
// geometry normal before the normal map in `geometryNormal`.
vec3 getNormal(out vec3 geometryNormal) {
    float faceDirection = gl_FrontFacing ? 1.0 : -1.0;
    vec3 n;
    if (shading.z > 0.5) {
        vec3 fdx = dFdx(vViewPosition);
        vec3 fdy = dFdy(vViewPosition);
        n = normalize(cross(fdx, fdy));
    } else {
        n = normalize(vNormal);
        if (shading.w > 1.5) n *= faceDirection;  // DoubleSide
        else if (shading.w > 0.5) n = -n;          // BackSide (FLIP_SIDED)
    }
    geometryNormal = n;
    if (maps0.y > 0.5) {
        vec2 normalUv = mapUv(UV_NORMAL);
        mat3 tbn = getTangentFrame(-vViewPosition, n, normalUv);
        if (shading.w > 1.5) {
            tbn[0] *= faceDirection;
            tbn[1] *= faceDirection;
        }
        vec3 mapN = texture(sampler2D(normalMap, normalMapSampler), normalUv).xyz * 2.0 - 1.0;
        mapN.xy *= shading.xy;
        n = normalize(tbn * mapN);
    }
    return n;
}

vec3 getEmissive() {
    vec3 e = emissive.rgb;
    if (maps1.y > 0.5) e *= texture(sampler2D(emissiveMap, emissiveMapSampler), mapUv(UV_EMISSIVE)).rgb;
    return e;
}

float getAmbientOcclusion() {
    if (maps1.x < 0.5) return 1.0;
    return (texture(sampler2D(aoMap, aoMapSampler), mapUv(UV_AO)).r - 1.0) * pbr.z + 1.0;
}

// ---- punctual lights -------------------------------------------------------------------
// Each light reports a direction towards the light (view space) and its color at the point.

struct IncidentLight { vec3 color; vec3 direction; };

IncidentLight getLight(int kind, int i, vec3 geometryPosition, vec3 worldNormal) {
    IncidentLight light;
    if (kind == 0) {
        light.direction = dirDirection[i].xyz;
        light.color = dirColor[i].rgb;
        if (dirColor[i].a >= 0.0) light.color *= getShadow(int(dirColor[i].a), worldNormal);
    } else if (kind == 1) {
        vec3 lVector = pointPosition[i].xyz - geometryPosition;
        light.direction = normalize(lVector);
        light.color = pointColor[i].rgb * getDistanceAttenuation(length(lVector), pointParams[i].x, pointParams[i].y);
    } else {
        vec3 lVector = spotPosition[i].xyz - geometryPosition;
        light.direction = normalize(lVector);
        float angleCos = dot(light.direction, spotDirection[i].xyz);
        float spotAttenuation = smoothstep(spotParams[i].z, spotParams[i].w, angleCos);
        light.color = spotColor[i].rgb * spotAttenuation * getDistanceAttenuation(length(lVector), spotParams[i].x, spotParams[i].y);
        if (spotColor[i].a >= 0.0 && spotAttenuation > 0.0) light.color *= getShadow(int(spotColor[i].a), worldNormal);
    }
    return light;
}

int lightCount(int kind) {
    return int(kind == 0 ? lightCounts.x : (kind == 1 ? lightCounts.y : lightCounts.z));
}

vec3 getIndirectIrradiance(vec3 normal) {
    vec3 irradiance = ambientLightColor.rgb;
    if (hemiSkyColor.a > 0.5) {
        float hemiDiffuseWeight = 0.5 * dot(normal, hemiDirection.xyz) + 0.5;
        irradiance += mix(hemiGroundColor.rgb, hemiSkyColor.rgb, hemiDiffuseWeight);
    }
    return irradiance;
}

// lightprobes_pars_fragment (three.js LightProbeGrid): L2 SH irradiance from the probe atlas.
// worldPos / worldNormal use the geometry normal, like three.js.
vec3 getLightProbeGridIrradiance(vec3 viewPos, vec3 viewGeometryNormal) {
    if (probesMin.w < 0.5) return vec3(0.0);
    vec3 worldPos = (viewMatrixInverse * vec4(viewPos, 1.0)).xyz;
    vec3 worldNormal = normalize((viewMatrixInverse * vec4(viewGeometryNormal, 0.0)).xyz);
    vec3 res = probesResolution.xyz;
    vec3 gridRange = probesMax.xyz - probesMin.xyz;
    vec3 probeSpacing = gridRange / res;
    vec3 samplePos = worldPos + worldNormal * probeSpacing * 0.5;
    vec3 margin = probeSpacing * 0.01;
    if (any(lessThan(samplePos, probesMin.xyz - margin)) || any(greaterThan(samplePos, probesMax.xyz + margin))) return vec3(0.0);
    vec3 uvw = clamp((samplePos - probesMin.xyz) / gridRange, 0.5 / res, 1.0 - 0.5 / res);
    float paddedSlices = res.z + 2.0;
    float atlasDepth = 7.0 * paddedSlices;
    float uvZBase = uvw.z * res.z + 1.0;
    vec4 s0 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, uvZBase / atlasDepth));
    vec4 s1 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + paddedSlices) / atlasDepth));
    vec4 s2 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + 2.0 * paddedSlices) / atlasDepth));
    vec4 s3 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + 3.0 * paddedSlices) / atlasDepth));
    vec4 s4 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + 4.0 * paddedSlices) / atlasDepth));
    vec4 s5 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + 5.0 * paddedSlices) / atlasDepth));
    vec4 s6 = texture(sampler3D(probesSH, probesSampler), vec3(uvw.xy, (uvZBase + 6.0 * paddedSlices) / atlasDepth));
    vec3 c0 = s0.xyz;
    vec3 c1 = vec3(s0.w, s1.xy);
    vec3 c2 = vec3(s1.zw, s2.x);
    vec3 c3 = s2.yzw;
    vec3 c4 = s3.xyz;
    vec3 c5 = vec3(s3.w, s4.xy);
    vec3 c6 = vec3(s4.zw, s5.x);
    vec3 c7 = s5.yzw;
    vec3 c8 = s6.xyz;
    float x = worldNormal.x, y = worldNormal.y, z = worldNormal.z;
    vec3 result = c0 * 0.886227;
    result += c1 * 2.0 * 0.511664 * y;
    result += c2 * 2.0 * 0.511664 * z;
    result += c3 * 2.0 * 0.511664 * x;
    result += c4 * 2.0 * 0.429043 * x * y;
    result += c5 * 2.0 * 0.429043 * y * z;
    result += c6 * (0.743125 * z * z - 0.247708);
    result += c7 * 2.0 * 0.429043 * x * z;
    result += c8 * 0.429043 * (x * x - y * y);
    return max(result, vec3(0.0));
}

// Lambert and Blinn-Phong (useSpecular selects Phong)
vec3 shadeClassic(vec4 diffuseColor, vec3 normal, vec3 geometryNormal, bool useSpecular) {
    vec3 viewDir = normalize(vViewPosition);
    vec3 geometryPosition = -vViewPosition;
    vec3 worldNormal = normalize((viewMatrixInverse * vec4(normalize(vNormal), 0.0)).xyz);
    vec3 directDiffuse = vec3(0.0);
    vec3 directSpecular = vec3(0.0);
    for (int kind = 0; kind < 3; kind++) {
        int count = lightCount(kind);
        for (int i = 0; i < 4; i++) {
            if (i >= count) break;
            IncidentLight light = getLight(kind, i, geometryPosition, worldNormal);
            vec3 irradiance = saturate1(dot(normal, light.direction)) * light.color;
            directDiffuse += irradiance * BRDF_Lambert(diffuseColor.rgb);
            if (useSpecular) directSpecular += irradiance * BRDF_BlinnPhong(light.direction, viewDir, normal, specular.rgb, specular.a);
        }
    }
    vec3 indirectDiffuse = (getIndirectIrradiance(normal) + getLightMapIrradiance() +
                            getLightProbeGridIrradiance(geometryPosition, geometryNormal)) * BRDF_Lambert(diffuseColor.rgb);
    indirectDiffuse *= getAmbientOcclusion();
    return directDiffuse + indirectDiffuse + directSpecular + getEmissive();
}
@end

//==============================================================================
// Fragment shaders, one per material type
//==============================================================================

@fs fs_basic
@include_block fs_common
void main() {
    vec4 diffuseColor = getDiffuseColor();
    // accumulation (baked indirect lighting only)
    vec3 indirectDiffuse = lightMapParams.x > 0.5 ? getLightMapIrradiance() * RECIPROCAL_PI : vec3(1.0);
    vec3 outgoingLight = indirectDiffuse * getAmbientOcclusion() * diffuseColor.rgb;
    frag_color = finalizeColor(vec4(outgoingLight, diffuseColor.a));
}
@end

@fs fs_lambert
@include_block fs_common
void main() {
    vec4 diffuseColor = getDiffuseColor();
    vec3 geometryNormal;
    vec3 normal = getNormal(geometryNormal);
    frag_color = finalizeColor(vec4(shadeClassic(diffuseColor, normal, geometryNormal, false), diffuseColor.a));
}
@end

@fs fs_phong
@include_block fs_common
void main() {
    vec4 diffuseColor = getDiffuseColor();
    vec3 geometryNormal;
    vec3 normal = getNormal(geometryNormal);
    frag_color = finalizeColor(vec4(shadeClassic(diffuseColor, normal, geometryNormal, true), diffuseColor.a));
}
@end

@fs fs_standard
@include_block fs_common
void main() {
    vec4 diffuseColor = getDiffuseColor();
    vec3 nonPerturbedNormal;
    vec3 normal = getNormal(nonPerturbedNormal);

    float roughnessFactor = pbr.x;
    float metalnessFactor = pbr.y;
    if (maps0.z > 0.5) roughnessFactor *= texture(sampler2D(roughnessMap, roughnessMapSampler), mapUv(UV_ROUGHNESS)).g;
    if (maps0.w > 0.5) metalnessFactor *= texture(sampler2D(metalnessMap, metalnessMapSampler), mapUv(UV_METALNESS)).b;

    // lights_physical_fragment
    vec3 dxy = max(abs(dFdx(nonPerturbedNormal)), abs(dFdy(nonPerturbedNormal)));
    float geometryRoughness = max(max(dxy.x, dxy.y), dxy.z);
    float roughness = min(max(roughnessFactor, 0.045) + geometryRoughness, 1.0);
    vec3 diffuseContribution = diffuseColor.rgb * (1.0 - metalnessFactor);
    vec3 specularColor = vec3(0.04);
    vec3 specularColorBlended = mix(specularColor, diffuseColor.rgb, metalnessFactor);
    float specularF90 = 1.0;

    vec3 viewDir = normalize(vViewPosition);
    vec3 geometryPosition = -vViewPosition;
    vec3 worldNormal = normalize((viewMatrixInverse * vec4(normalize(vNormal), 0.0)).xyz);
    float dotNV = saturate1(dot(normal, viewDir));
    vec2 dfg = texture(sampler2D(dfgLUT, dfgSampler), vec2(roughness, dotNV)).rg;
    float EssMs = dfg.x + dfg.y;
    vec3 multiScatteringCompensation = 1.0 + specularColorBlended * (1.0 / EssMs - 1.0);

    vec3 directDiffuse = vec3(0.0);
    vec3 directSpecular = vec3(0.0);
    for (int kind = 0; kind < 3; kind++) {
        int count = lightCount(kind);
        for (int i = 0; i < 4; i++) {
            if (i >= count) break;
            IncidentLight light = getLight(kind, i, geometryPosition, worldNormal);
            float dotNL = saturate1(dot(normal, light.direction));
            vec3 irradiance = dotNL * light.color;
            directSpecular += irradiance * BRDF_GGX(light.direction, viewDir, normal, specularColorBlended, specularF90, roughness) * multiScatteringCompensation;
            vec3 halfDir = normalize(light.direction + viewDir);
            vec3 F = F_Schlick(specularColor, specularF90, saturate1(dot(viewDir, halfDir)));
            directDiffuse += irradiance * BRDF_Lambert(diffuseContribution) * (1.0 - F);
        }
    }

    // indirect light: ambient / hemisphere irradiance, plus the environment map
    vec3 irradiance = getIndirectIrradiance(normal) + getLightMapIrradiance() +
                      getLightProbeGridIrradiance(geometryPosition, nonPerturbedNormal);
    vec3 iblIrradiance = vec3(0.0);
    vec3 radiance = vec3(0.0);
    if (maps1.z > 0.5) {
        float maxMip = fogParams.w;
        vec3 worldN = normalize((viewMatrixInverse * vec4(normal, 0.0)).xyz);
        iblIrradiance = PI * textureLod(samplerCube(envMap, envMapSampler), worldN, maxMip).rgb * pbr.w;
        vec3 reflectVec = reflect(-viewDir, normal);
        reflectVec = normalize(mix(reflectVec, normal, pow2(pow2(roughness))));
        reflectVec = normalize((viewMatrixInverse * vec4(reflectVec, 0.0)).xyz);
        float rMip = clamp(roughness, 0.0, 1.0);
        radiance = textureLod(samplerCube(envMap, envMapSampler), reflectVec, maxMip * rMip * (2.0 - rMip)).rgb * pbr.w; // roughnessToMip
    }

    // RE_IndirectDiffuse_Physical (ambient + hemisphere)
    vec3 ssD = vec3(0.0), msD = vec3(0.0);
    computeMultiscattering(dfg, specularColor, specularF90, ssD, msD);
    vec3 indirectDiffuse = irradiance * BRDF_Lambert(diffuseContribution) * (1.0 - ssD - msD);

    // RE_IndirectSpecular_Physical (environment)
    vec3 ssDiel = vec3(0.0), msDiel = vec3(0.0), ssMet = vec3(0.0), msMet = vec3(0.0);
    computeMultiscattering(dfg, specularColor, specularF90, ssDiel, msDiel);
    computeMultiscattering(dfg, diffuseColor.rgb, specularF90, ssMet, msMet);
    vec3 singleScattering = mix(ssDiel, ssMet, metalnessFactor);
    vec3 multiScattering = mix(msDiel, msMet, metalnessFactor);
    vec3 cosineWeightedIrradiance = iblIrradiance * RECIPROCAL_PI;
    vec3 indirectSpecular = radiance * singleScattering + multiScattering * cosineWeightedIrradiance;
    indirectDiffuse += diffuseContribution * (1.0 - (ssDiel + msDiel)) * cosineWeightedIrradiance;

    // aomap_fragment
    if (maps1.x > 0.5) {
        float ambientOcclusion = getAmbientOcclusion();
        indirectDiffuse *= ambientOcclusion;
        if (maps1.z > 0.5) indirectSpecular *= computeSpecularOcclusion(dotNV, ambientOcclusion, roughness);
    }

    vec3 outgoingLight = directDiffuse + indirectDiffuse + directSpecular + indirectSpecular + getEmissive();
    frag_color = finalizeColor(vec4(outgoingLight, diffuseColor.a));
}
@end

@fs fs_normal
@include_block fs_common
void main() {
    // MeshNormalMaterial writes the packed view-space normal, with no color-space conversion
    vec3 geometryNormal;
    vec3 n = getNormal(geometryNormal);
    frag_color = vec4(n * 0.5 + 0.5, diffuse.a);
}
@end

// shadow map pass: MeshDepthMaterial with BasicDepthPacking writes 1 - depth to color
// (what ShadowMapViewer shows); the depth attachment is what lighting samples
@fs fs_depth
@include_block fs_common
void main() {
    if (maps1.w > 0.0 && getDiffuseColor().a < maps1.w) discard;
    frag_color = vec4(vec3(1.0 - gl_FragCoord.z), 1.0);
}
@end

@program basic_std vs_std fs_basic
@program basic_inst vs_inst fs_basic
@program basic_skin vs_skin fs_basic
@program lambert_std vs_std fs_lambert
@program lambert_inst vs_inst fs_lambert
@program lambert_skin vs_skin fs_lambert
@program phong_std vs_std fs_phong
@program phong_inst vs_inst fs_phong
@program phong_skin vs_skin fs_phong
@program standard_std vs_std fs_standard
@program standard_inst vs_inst fs_standard
@program standard_skin vs_skin fs_standard
@program normal_std vs_std fs_normal
@program normal_inst vs_inst fs_normal
@program normal_skin vs_skin fs_normal
@program depth_std vs_std fs_depth
@program depth_inst vs_inst fs_depth
@program depth_skin vs_skin fs_depth

//==============================================================================
// Background: equirectangular or cube environment drawn behind everything
//==============================================================================

@vs vs_background
@hlsl_options fixup_clipspace
@msl_options fixup_clipspace
layout(binding=0) uniform bg_vs_params {
    mat4 inverseViewProjection;   // inverse of (projection * view rotation)
};
layout(location=0) in vec3 position;
out vec3 vDirection;
void main() {
    gl_Position = vec4(position.xy, 1.0, 1.0);
    vec4 p = inverseViewProjection * vec4(position.xy, 1.0, 1.0);
    vDirection = p.xyz / p.w;
}
@end

@fs fs_background
layout(binding=1) uniform bg_fs_params {
    vec4 bgParams;   // x: type (0 equirect, 1 cube), y: intensity, z: blurriness mip, w: unused
    vec4 bgOutput;   // x: toneMapping, y: exposure, z: sRGB output
};
layout(binding=0) uniform texture2D equirectMap;
layout(binding=0) uniform sampler equirectSampler;
layout(binding=6) uniform textureCube cubeMap;
layout(binding=6) uniform sampler cubeSampler;
in vec3 vDirection;
out vec4 frag_color;
#define RECIPROCAL_PI 0.3183098861837907
#define RECIPROCAL_PI2 0.15915494309189535

vec3 sRGBTransferOETF(vec3 value) {
    return mix(pow(value, vec3(0.41666)) * 1.055 - vec3(0.055), value * 12.92, vec3(lessThanEqual(value, vec3(0.0031308))));
}
vec3 RRTAndODTFit(vec3 v) {
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}
vec3 toneMapSimple(vec3 color, float type, float exposure) {
    if (type < 0.5) return color;
    if (type < 1.5) return clamp(exposure * color, 0.0, 1.0);
    if (type < 2.5) { color *= exposure; return clamp(color / (vec3(1.0) + color), 0.0, 1.0); }
    // ACES for everything else (the background rarely uses another curve)
    const mat3 ACESInputMat = mat3(vec3(0.59719, 0.07600, 0.02840), vec3(0.35458, 0.90834, 0.13383), vec3(0.04823, 0.01566, 0.83777));
    const mat3 ACESOutputMat = mat3(vec3(1.60475, -0.10208, -0.00327), vec3(-0.53108, 1.10813, -0.07276), vec3(-0.07367, -0.00605, 1.07602));
    color *= exposure / 0.6;
    color = ACESInputMat * color;
    color = RRTAndODTFit(color);
    color = ACESOutputMat * color;
    return clamp(color, 0.0, 1.0);
}
void main() {
    vec3 dir = normalize(vDirection);
    vec3 c;
    if (bgParams.x < 0.5) {
        // equirectUv
        float u = atan(dir.z, dir.x) * RECIPROCAL_PI2 + 0.5;
        float v = asin(clamp(dir.y, -1.0, 1.0)) * RECIPROCAL_PI + 0.5;
        c = textureLod(sampler2D(equirectMap, equirectSampler), vec2(u, v), 0.0).rgb;
    } else {
        c = textureLod(samplerCube(cubeMap, cubeSampler), dir, bgParams.z).rgb;
    }
    c *= bgParams.y;
    c = toneMapSimple(c, bgOutput.x, bgOutput.y);
    if (bgOutput.z > 0.5) c = sRGBTransferOETF(c);
    frag_color = vec4(c, 1.0);
}
@end

@program background vs_background fs_background
