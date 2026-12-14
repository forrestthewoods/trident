// tri_shaders.glsl -- trident's built-in material shaders, in sokol-shdc's annotated GLSL.
//
// Compile with tools/compile_shaders.sh, which writes tri_shaders.glsl.h next to this file.
// The generated header is committed, so building trident does not need sokol-shdc.
//
// The lighting math follows three.js's ShaderChunk library (MIT License,
// Copyright 2010-2026 three.js authors): BRDF_Lambert, F_Schlick, D_BlinnPhong,
// BRDF_BlinnPhong, getDistanceAttenuation and sRGBTransferOETF are adapted from
// common.glsl.js, bsdfs.glsl.js, lights_pars_begin.glsl.js and
// colorspace_pars_fragment.glsl.js.
//
// Lighting happens in view space, like three.js. Light directions and positions are
// transformed into view space on the CPU.

@vs vs
// three.js projection matrices produce GL clip space (z in -w..w). D3D11 and Metal
// want 0..w, so let SPIRV-Cross remap it in the generated HLSL and MSL.
@hlsl_options fixup_clipspace
@msl_options fixup_clipspace

layout(binding=0) uniform vs_params {
    mat4 modelMatrix;
    mat4 modelViewMatrix;
    mat4 projectionMatrix;
    mat4 normalMatrix;  // upper-left 3x3 is the view-space normal matrix
};

layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;

out vec3 vNormal;
out vec3 vViewPosition;
out vec2 vUv;

void main() {
    vec4 mvPosition = modelViewMatrix * vec4(position, 1.0);
    vViewPosition = -mvPosition.xyz;
    vNormal = normalize(mat3(normalMatrix) * normal);
    vUv = uv;
    gl_Position = projectionMatrix * mvPosition;
}
@end

@block common_fs
#define TRI_MAX_DIR_LIGHTS 4
#define TRI_MAX_POINT_LIGHTS 4
#define PI 3.141592653589793
#define RECIPROCAL_PI 0.3183098861837907

layout(binding=1) uniform fs_params {
    vec4 diffuse;            // rgb: color (linear), a: opacity
    vec4 emissive;           // rgb: emissive * emissiveIntensity
    vec4 specular;           // rgb: specular color, a: shininess
    vec4 ambientLightColor;  // rgb: sum of ambient lights (color * intensity)
    vec4 dirLightDirection[TRI_MAX_DIR_LIGHTS];   // view space, points towards the light
    vec4 dirLightColor[TRI_MAX_DIR_LIGHTS];
    vec4 pointLightPosition[TRI_MAX_POINT_LIGHTS]; // view space
    vec4 pointLightColor[TRI_MAX_POINT_LIGHTS];
    vec4 pointLightParams[TRI_MAX_POINT_LIGHTS];   // x: distance, y: decay
    vec4 params;  // x: dir light count, y: point light count, z: side (0 front, 1 back, 2 double), w: flat shading
};

in vec3 vNormal;
in vec3 vViewPosition;
in vec2 vUv;

out vec4 frag_color;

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
    float dotNH = clamp(dot(normal, halfDir), 0.0, 1.0);
    float dotVH = clamp(dot(viewDir, halfDir), 0.0, 1.0);
    vec3 F = F_Schlick(specularColor, 1.0, dotVH);
    float G = 0.25;  // G_BlinnPhong_Implicit
    float D = D_BlinnPhong(shininess, dotNH);
    return F * (G * D);
}

float getDistanceAttenuation(float lightDistance, float cutoffDistance, float decayExponent) {
    float distanceFalloff = 1.0 / max(pow(lightDistance, decayExponent), 0.01);
    if (cutoffDistance > 0.0) {
        float r = clamp(1.0 - pow(lightDistance / cutoffDistance, 4.0), 0.0, 1.0);
        distanceFalloff *= r * r;
    }
    return distanceFalloff;
}

vec3 sRGBTransferOETF(vec3 value) {
    return mix(pow(value, vec3(0.41666)) * 1.055 - vec3(0.055), value * 12.92,
               vec3(lessThanEqual(value, vec3(0.0031308))));
}

// normal_fragment_begin
vec3 getNormal() {
    if (params.w > 0.5) {
        vec3 fdx = dFdx(vViewPosition);
        vec3 fdy = dFdy(vViewPosition);
        return normalize(cross(fdx, fdy));
    }
    vec3 n = normalize(vNormal);
    if (params.z > 1.5) {
        n *= gl_FrontFacing ? 1.0 : -1.0;  // DoubleSide
    } else if (params.z > 0.5) {
        n = -n;                            // BackSide (FLIP_SIDED)
    }
    return n;
}

// Sums direct and indirect light for Lambert (useSpecular = false) and Blinn-Phong.
vec3 computeLighting(vec3 normal, vec3 diffuseColor, bool useSpecular) {
    vec3 viewDir = normalize(vViewPosition);
    vec3 geometryPosition = -vViewPosition;
    vec3 directDiffuse = vec3(0.0);
    vec3 directSpecular = vec3(0.0);
    int numDir = int(params.x);
    int numPoint = int(params.y);
    for (int i = 0; i < TRI_MAX_DIR_LIGHTS; i++) {
        if (i >= numDir) break;
        vec3 lightDir = dirLightDirection[i].xyz;
        vec3 irradiance = clamp(dot(normal, lightDir), 0.0, 1.0) * dirLightColor[i].rgb;
        directDiffuse += irradiance * BRDF_Lambert(diffuseColor);
        if (useSpecular) {
            directSpecular += irradiance * BRDF_BlinnPhong(lightDir, viewDir, normal, specular.rgb, specular.a);
        }
    }
    for (int i = 0; i < TRI_MAX_POINT_LIGHTS; i++) {
        if (i >= numPoint) break;
        vec3 lVector = pointLightPosition[i].xyz - geometryPosition;
        vec3 lightDir = normalize(lVector);
        vec3 color = pointLightColor[i].rgb * getDistanceAttenuation(length(lVector), pointLightParams[i].x, pointLightParams[i].y);
        vec3 irradiance = clamp(dot(normal, lightDir), 0.0, 1.0) * color;
        directDiffuse += irradiance * BRDF_Lambert(diffuseColor);
        if (useSpecular) {
            directSpecular += irradiance * BRDF_BlinnPhong(lightDir, viewDir, normal, specular.rgb, specular.a);
        }
    }
    vec3 indirectDiffuse = ambientLightColor.rgb * BRDF_Lambert(diffuseColor);
    return directDiffuse + indirectDiffuse + directSpecular + emissive.rgb;
}
@end

@fs fs_basic
@include_block common_fs
void main() {
    frag_color = vec4(sRGBTransferOETF(diffuse.rgb), diffuse.a);
}
@end

@fs fs_lambert
@include_block common_fs
void main() {
    vec3 outgoingLight = computeLighting(getNormal(), diffuse.rgb, false);
    frag_color = vec4(sRGBTransferOETF(outgoingLight), diffuse.a);
}
@end

@fs fs_phong
@include_block common_fs
void main() {
    vec3 outgoingLight = computeLighting(getNormal(), diffuse.rgb, true);
    frag_color = vec4(sRGBTransferOETF(outgoingLight), diffuse.a);
}
@end

@fs fs_normal
@include_block common_fs
void main() {
    // MeshNormalMaterial writes the packed view-space normal with no color-space conversion.
    frag_color = vec4(getNormal() * 0.5 + 0.5, diffuse.a);
}
@end

@program basic vs fs_basic
@program lambert vs fs_lambert
@program phong vs fs_phong
@program normal vs fs_normal
