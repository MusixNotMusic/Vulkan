// PBRT Chapter 11.1 "Volume Scattering Processes" - Dragon Illuminated by a
// Spotlight through Fog (included by scene.frag; MATERIAL_PBR_DRAGONFOG_SCENE
// and MATERIAL_PBR_DRAGONFOG_FOG branches).
//
// Scene: the Stanford xyzrgb_dragon scan (249,882 triangles, converted from
// the user-supplied xyzrgb_dragon.obj into a DRG1 mesh) on a carved stone
// plinth inside a dark gallery, lit by a warm spotlight through fog. The
// untextured scan uses procedural world-space patina. The gallery is filled
// with a participating fog medium:
//   absorption      sigma_a(p) = (1 - albedo) * sigma_t(p)
//   scattering      sigma_s(p) = albedo * sigma_t(p)
//   beam transmittance  Tr(p0,p1) = exp(-integral sigma_t ds)
//   single scattering   Ls(p,wo) = integral Tr(ro,p) sigma_s(p) p(wo,wi)
//                                   Li(p) V(p) dl
// The spotlight is attenuated by inverse-square distance and its soft cone
// falloff; V(p) is a soft volumetric shadow traced against a 128x68x96 signed
// distance volume of the Y-up dragon (scene-set binding 1, R8 V3D1, encoded in
// [-0.15, +0.15] m with positive distance inside the sculpture). A two-lobe
// Henyey-Greenstein phase function (back lobe g from the app, default -0.28,
// plus a forward lobe +0.55) keeps the shaft readable while orbiting and adds
// a silver lining when looking toward the lamp. Camera rays accumulate
// transmittance and in-scattered radiance until they reach the dragon SDF,
// the plinth, the floor, or leave the fog volume; surface shaders multiply
// their radiance by the same camera-path transmittance.
//
// Push-constant mapping:
//   MATERIAL_PBR_DRAGONFOG_SCENE (dragon / floor / plinth raster draws)
//     pc.specular      0 dragon, 1 gallery floor, 2 carved plinth
//     pc.roughness     dragon material: 0 gilded bronze, 1 ivory porcelain, 2 jade
//     pc.metallic      effective view: 0 final, 1 scattering only, 2 fog off
//     pc.transmission  fog density scale
//     textureId        optional dragon albedo/crease texture (0 = white,
//                      procedural patina is always applied)
//   MATERIAL_PBR_DRAGONFOG_FOG (additive full-screen quad)
//     pc.specular      effective view: 0 final, 1 scattering only, 2 fog off
//     pc.roughness     fog density scale
//     pc.emissive      Henyey-Greenstein anisotropy g
//     pc.transmission  primary ray-march sample count (24..96)
// Shared spotlight: scene.lightPosition.xyz = position, lightColor = color,
// scene.pbrFog.z (cloudMistStrength) = radiant intensity.

const float DF_PI = 3.14159265359;
const float DF_TWO_PI = 6.28318530718;

const vec3 DF_SPOT_TARGET = vec3(0.0, 0.72, 0.0);
const float DF_SPOT_COS_INNER = 0.98901586;  // cos(8.5 deg)
const float DF_SPOT_COS_OUTER = 0.96814764;  // cos(14.5 deg)

// Dragon SDF volume domain (model-local bounds of the Y-up xyzrgb dragon,
// before the plinth offset).
const vec3 DF_SDF_MIN = vec3(-1.22, -0.06, -0.86);
const vec3 DF_SDF_MAX = vec3(1.22, 1.12, 0.86);
const float DF_SDF_RANGE = 0.15;
const float DF_DAIS_H = 0.16;

// Participating medium parameters.
const float DF_FOG_SIGMA = 0.075;      // extinction at unit density scale (1/m)
const float DF_FOG_ALBEDO = 0.94;      // single-scattering albedo sigma_s/sigma_t
const float DF_FOG_GAIN = 2.45;        // radiance unit scale for the spotlight
const vec3 DF_FOG_AMBIENT = vec3(0.007, 0.011, 0.020);  // multiple-scatter fill
const vec3 DF_FOG_BOX_MIN = vec3(-6.5, 0.0, -6.5);
const vec3 DF_FOG_BOX_MAX = vec3(6.5, 6.0, 6.5);

const int DF_VIEW_FINAL = 0;
const int DF_VIEW_SCATTER = 1;
const int DF_VIEW_NO_FOG = 2;

// ---------------------------------------------------------------------------
// Small math / noise helpers
// ---------------------------------------------------------------------------

float dfHash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float dfNoise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = dfHash12(i);
    float b = dfHash12(i + vec2(1.0, 0.0));
    float c = dfHash12(i + vec2(0.0, 1.0));
    float d = dfHash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float dfFbm2(vec2 p) {
    float a = dfNoise2(p);
    float b = dfNoise2(p * 2.07 + vec2(17.3, 9.1));
    float c = dfNoise2(p * 4.11 + vec2(-4.7, 21.9));
    return a * 0.58 + b * 0.28 + c * 0.14;
}

float dfHash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float dfNoise3(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = dfHash13(i);
    float n100 = dfHash13(i + vec3(1.0, 0.0, 0.0));
    float n010 = dfHash13(i + vec3(0.0, 1.0, 0.0));
    float n110 = dfHash13(i + vec3(1.0, 1.0, 0.0));
    float n001 = dfHash13(i + vec3(0.0, 0.0, 1.0));
    float n101 = dfHash13(i + vec3(1.0, 0.0, 1.0));
    float n011 = dfHash13(i + vec3(0.0, 1.0, 1.0));
    float n111 = dfHash13(i + vec3(1.0, 1.0, 1.0));
    float nx00 = mix(n000, n100, f.x);
    float nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x);
    float nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float dfPhaseHG(float cosTheta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1.0e-4);
    return (1.0 - g2) / (4.0 * DF_PI * pow(denom, 1.5));
}

// Two-lobe Henyey-Greenstein phase function: a back-scattering lobe (g from
// the app, default -0.28) keeps the shaft visible from the lamp side / front
// orbit positions while a forward lobe (g = +0.55) adds the bright silver
// lining when the camera orbits behind the sculpture and looks toward the lamp.
float dfPhaseMixed(float cosTheta, float g) {
    return 0.62 * dfPhaseHG(cosTheta, g) + 0.38 * dfPhaseHG(cosTheta, 0.55);
}

// ---------------------------------------------------------------------------
// Dragon signed-distance volume + soft volumetric shadow
// ---------------------------------------------------------------------------

float dfSdfWorld(vec3 p) {
    vec3 local = p - vec3(0.0, DF_DAIS_H, 0.0);
    vec3 q = (local - DF_SDF_MIN) / (DF_SDF_MAX - DF_SDF_MIN);
    if (any(lessThan(q, vec3(0.0))) || any(greaterThan(q, vec3(1.0)))) {
        return -DF_SDF_RANGE;
    }
    float stored = textureLod(uCloudVolume, q, 0.0).r;
    return stored * (2.0 * DF_SDF_RANGE) - DF_SDF_RANGE;
}

// First front-face entry of the camera ray into the dragon SDF (or -1).
float dfDragonRayHit(vec3 ro, vec3 rd, float tMax) {
    vec3 bmin = DF_SDF_MIN + vec3(0.0, DF_DAIS_H, 0.0);
    vec3 bmax = DF_SDF_MAX + vec3(0.0, DF_DAIS_H, 0.0);
    vec3 inv = 1.0 / (sign(rd) * max(abs(rd), vec3(1.0e-6)));
    vec3 a = (bmin - ro) * inv;
    vec3 b = (bmax - ro) * inv;
    vec3 lo = min(a, b);
    vec3 hi = max(a, b);
    float t0 = max(max(lo.x, lo.y), lo.z);
    float t1 = min(min(hi.x, hi.y), hi.z);
    if (t1 <= max(t0, 0.0)) {
        return -1.0;
    }
    float t = max(t0, 0.0) + 0.002;
    float tEnd = min(t1, tMax);
    for (int i = 0; i < 22; ++i) {
        vec3 p = ro + rd * t;
        float s = dfSdfWorld(p);       // positive inside the sculpture
        if (s > -0.0015) {
            return t;
        }
        t += max(-s * 0.92, 0.006);
        if (t > tEnd) {
            break;
        }
    }
    return -1.0;
}

// SDF ambient occlusion (3 outward samples): crevices and contact regions
// receive positive SDF values and darken.
float dfSdfAo(vec3 p, vec3 n) {
    float occ = 0.0;
    const float radii[3] = float[3](0.035, 0.085, 0.17);
    const float weights[3] = float[3](0.55, 0.32, 0.20);
    for (int i = 0; i < 3; ++i) {
        float s = dfSdfWorld(p + n * radii[i]);
        occ += weights[i] * clamp(s / (radii[i] * 0.80), 0.0, 1.0);
    }
    return clamp(1.0 - 0.85 * occ, 0.12, 1.0);
}

// Convex distance bound used by the soft shadow march: inside the SDF box it
// is the (clamped) surface distance; outside the box it grows with the true
// distance to the bounding box, so the penumbra fades out smoothly instead of
// jumping when a ray leaves the data domain.
float dfDragonSurfaceDist(vec3 p) {
    float s = dfSdfWorld(p);
    vec3 bmin = DF_SDF_MIN + vec3(0.0, DF_DAIS_H, 0.0);
    vec3 bmax = DF_SDF_MAX + vec3(0.0, DF_DAIS_H, 0.0);
    vec3 outside = max(max(bmin - p, p - bmax), vec3(0.0));
    return max(-s, length(outside));
}

// Soft volumetric visibility from p toward direction L (toward the light).
// Classic SDF penumbra estimate gives smooth edges in fog and on surfaces.
// A quick ray/hull test rejects beams that cannot touch the penumbra region.
float dfDragonShadow(vec3 p, vec3 L, float maxDist) {
    const float hullMargin = 1.25;
    vec3 dragonOffset = vec3(0.0, DF_DAIS_H, 0.0);
    vec3 bmin = DF_SDF_MIN + dragonOffset - vec3(hullMargin);
    vec3 bmax = DF_SDF_MAX + dragonOffset + vec3(hullMargin);
    vec3 inv = 1.0 / (sign(L) * max(abs(L), vec3(1.0e-6)));
    vec3 a = (bmin - p) * inv;
    vec3 b = (bmax - p) * inv;
    vec3 lo = min(a, b);
    vec3 hi = max(a, b);
    float boxNear = max(max(lo.x, lo.y), lo.z);
    float boxFar = min(min(hi.x, hi.y), hi.z);
    if (boxFar < max(boxNear, 0.0) || boxNear > maxDist) {
        return 1.0;
    }

    float t = max(boxNear, 0.02);
    float res = 1.0;
    for (int i = 0; i < 16; ++i) {
        vec3 q = p + L * t;
        float s = dfSdfWorld(q);       // positive inside the sculpture
        if (s > -0.003) {
            return 0.0;
        }
        float d = dfDragonSurfaceDist(q);
        res = min(res, 5.5 * d / max(t, 0.05));
        t += clamp(d, 0.025, 0.40);
        if (t > maxDist) {
            break;
        }
    }
    return clamp(res, 0.0, 1.0);
}

// ---------------------------------------------------------------------------
// Spotlight + participating medium
// ---------------------------------------------------------------------------

vec3 dfSpotDirection() {
    return normalize(DF_SPOT_TARGET - scene.lightPosition.xyz);
}

float dfSpotIntensity() {
    return max(scene.pbrFog.z, 0.0);
}

// Radiance arriving from the spotlight at p along unit direction L (to light).
vec3 dfSpotRadianceAt(vec3 p, vec3 L) {
    float dist2 = dot(scene.lightPosition.xyz - p, scene.lightPosition.xyz - p);
    float cone = smoothstep(DF_SPOT_COS_OUTER, DF_SPOT_COS_INNER, dot(-L, dfSpotDirection()));
    return scene.lightColor.rgb * (dfSpotIntensity() * cone / (dist2 + 0.30));
}

// Inhomogeneous participating medium density: height falloff + slowly
// billowing procedural fog wisps (unit mean around ~0.95).
float dfFogHeight(float y) {
    return mix(1.22, 0.56, smoothstep(0.0, 6.0, y));
}

float dfFogDensityRel(vec3 p, float time) {
    vec3 drift = vec3(time * 0.020, -time * 0.034, time * 0.013);
    vec3 q = p * 0.48 + drift;
    float n = dfNoise3(q);
    float n2 = dfNoise3(q * 2.37 + vec3(3.1, 7.7, -1.9));
    float wisp = 0.16 + 1.68 * n + 0.42 * (n2 - 0.5) +
                 0.10 * sin(q.x * 3.1 + q.z * 2.3 + time * 0.35);
    return dfFogHeight(p.y) * clamp(wisp, 0.05, 2.05);
}

// Cheap smooth density used outside the spotlight cone (extinction and
// ambient haze there do not need the detailed wisp noise).
float dfFogDensityCheap(vec3 p) {
    return dfFogHeight(p.y) * 0.95;
}

// Camera-path beam transmittance Tr(ro, p) = exp(-integral sigma_t ds),
// evaluated with four midpoint taps through the medium.
float dfCameraTransmittance(vec3 p, float densityScale, float time) {
    vec3 ro = scene.cameraPosition.xyz;
    vec3 d = p - ro;
    float dist = length(d);
    vec3 dir = d / max(dist, 1.0e-4);
    float acc = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec3 q = ro + dir * (dist * (0.125 + 0.25 * float(i)));
        q.y = clamp(q.y, 0.0, 6.0);
        acc += dfFogDensityRel(q, time);
    }
    float sigmaT = DF_FOG_SIGMA * densityScale * acc * 0.25;
    return exp(-sigmaT * dist);
}

// ---------------------------------------------------------------------------
// Studio environment + GGX BRDF helpers
// ---------------------------------------------------------------------------

vec3 dfStudioEnv(vec3 d) {
    vec3 dir = normalize(d);
    float up = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 col = mix(vec3(0.012, 0.015, 0.022), vec3(0.040, 0.055, 0.080), up);
    // Cool soft box behind-left, giving metallic silhouettes readable edges.
    float cool = smoothstep(0.45, 0.95, dot(dir, normalize(vec3(-0.55, 0.50, -0.66))));
    col += vec3(0.30, 0.42, 0.62) * cool * 0.36;
    float coolStrip = smoothstep(0.90, 0.995, dot(dir, normalize(vec3(0.10, 0.92, -0.38))));
    col += vec3(0.75, 0.85, 1.0) * coolStrip * 0.42;
    // Faint warm bounce opposite the key.
    float warm = smoothstep(0.50, 0.95, dot(dir, normalize(vec3(0.55, -0.20, 0.66))));
    col += vec3(0.38, 0.22, 0.09) * warm * 0.65;
    return col;
}

float dfD_GGX(float ndh, float a) {
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (DF_PI * d * d + 1.0e-7);
}

float dfG1(float ndx, float k) {
    return ndx / max(ndx * (1.0 - k) + k, 1.0e-5);
}

vec3 dfFresnel(vec3 f0, float u) {
    float t = pow(clamp(1.0 - u, 0.0, 1.0), 5.0);
    return f0 + (vec3(1.0) - f0) * t;
}

vec3 dfEvalBRDF(vec3 N, vec3 V, vec3 L, vec3 base, float metallic, float roughness, vec3 radiance) {
    float ndl = max(dot(N, L), 0.0);
    if (ndl <= 0.0) {
        return vec3(0.0);
    }
    float ndv = max(dot(N, V), 1.0e-4);
    vec3 H = normalize(L + V);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);
    vec3 f0 = mix(vec3(0.04), base, metallic);
    float rough = max(roughness, 0.04);
    float a = rough * rough;
    float D = dfD_GGX(ndh, a);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = dfG1(ndl, k) * dfG1(ndv, k);
    vec3 F = dfFresnel(f0, vdh);
    vec3 spec = (D * G) * F / (4.0 * ndl * ndv + 1.0e-4);
    vec3 diff = (1.0 - metallic) * base / DF_PI;
    return (diff + spec) * radiance * ndl;
}

vec3 dfEnvSpecular(vec3 N, vec3 V, vec3 f0, float roughness, float metallic) {
    vec3 R = reflect(-V, N);
    float ndv = max(dot(N, V), 0.001);
    vec3 fEnv = f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow(1.0 - ndv, 5.0);
    return dfStudioEnv(R) * fEnv * mix(0.45, 1.0, metallic);
}

vec3 dfAmbientDiffuse(vec3 N, vec3 base, float metallic) {
    vec3 amb = mix(scene.pbrGroundAmbient.rgb, scene.pbrSkyAmbient.rgb,
                   clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
    return (1.0 - metallic) * base * amb;
}

// ---------------------------------------------------------------------------
// Surface shading: dragon / gallery floor / plinth
// ---------------------------------------------------------------------------

vec3 dfShadeDragon(vec3 p, vec3 N, vec3 V, int material) {
    // xyzrgb_dragon has no UV texture: uTexture falls back to the 1x1 white
    // texture (texLum = 1). Procedural 3D patina in world space adds subtle
    // bronze/pore variation across the 250k-triangle scan; the texture path
    // still modulates creases when a textured dragon asset is supplied.
    vec3 tex = texture(uTexture, vUV).rgb;
    float texLum = dot(tex, vec3(0.299, 0.587, 0.114));
    float pn = dfNoise3(p * vec3(4.3, 5.1, 4.7) + vec3(1.7, 3.1, 5.3));
    float pn2 = dfNoise3(p * vec3(11.0, 12.5, 10.8) + vec3(-3.2, 1.4, 7.6));
    float patina = smoothstep(0.30, 0.78, 0.62 * pn + 0.38 * pn2);
    float crease = texLum * mix(0.83, 1.0, patina);
    float detail = smoothstep(0.78, 0.99, crease);

    vec3 tint;
    float metallic;
    float rough;
    float sss;
    if (material == 1) {
        // Ivory porcelain (glazed dielectric, warm subsurface wrap).
        tint = vec3(0.90, 0.87, 0.81);
        metallic = 0.0;
        rough = 0.19;
        sss = 0.20;
    } else if (material == 2) {
        // Deep celadon jade.
        tint = vec3(0.15, 0.43, 0.35);
        metallic = 0.12;
        rough = 0.22;
        sss = 0.42;
    } else {
        // Gilded bronze (default): metallic gold with patinated crevices.
        tint = vec3(0.96, 0.67, 0.28);
        metallic = 1.0;
        rough = 0.25;
        sss = 0.0;
    }
    vec3 albedo = tint * mix(0.74, 1.04, detail);
    rough = clamp(rough + (1.0 - detail) * 0.14, 0.07, 0.68);

    vec3 toLight = scene.lightPosition.xyz - p;
    float dl = length(toLight);
    vec3 L = toLight / max(dl, 1.0e-4);
    vec3 radiance = dfSpotRadianceAt(p, L);
    float ndl = max(dot(N, L), 0.0);
    float shadow = ndl > 0.0 ? dfDragonShadow(p + N * 0.026, L, dl) : 0.0;

    vec3 col = dfEvalBRDF(N, V, L, albedo, metallic, rough, radiance) * shadow;
    if (sss > 0.0) {
        // Wrapped diffuse + back-scattered translucency for porcelain / jade.
        float wrap = clamp((dot(N, L) + 0.55) / 1.55, 0.0, 1.0);
        float back = pow(clamp(dot(-N, L) * 0.5 + 0.5, 0.0, 1.0), 2.0);
        col += albedo * radiance * (sss * 0.17) * (wrap * 0.55 + back * 0.45) * mix(0.45, 1.0, shadow);
    }

    float ao = dfSdfAo(p, N);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    col += dfAmbientDiffuse(N, albedo, metallic) * ao;
    col += dfEnvSpecular(N, V, f0, rough, metallic) * ao;

    // Cool grazing rim keeps the sculpture readable against the dark gallery.
    float rim = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 3.2);
    col += vec3(0.055, 0.082, 0.125) * rim * (0.25 + 0.75 * ao);
    return col;
}

vec3 dfShadeFloor(vec3 p, vec3 N, vec3 V) {
    float r = length(p.xz);
    // Classic polished checkerboard paving: alternating near-black and warm
    // ivory marble squares (0.60 m) aligned symmetrically about the plinth.
    const float tileSize = 0.60;
    vec2 g = p.xz / tileSize + vec2(0.5);
    vec2 id = floor(g);
    vec2 f = fract(g);
    vec2 edge = min(f, 1.0 - f);
    vec2 aa = fwidth(g) * 1.25 + vec2(1.0e-4);
    float edgeDist = min(edge.x, edge.y);
    float grout = 1.0 - smoothstep(0.0, max(aa.x, aa.y) * 1.6, edgeDist);
    float bevel = 1.0 - smoothstep(0.0, 0.055, edgeDist);
    float checker = mod(id.x + id.y, 2.0);
    float tileTone = 0.90 + 0.20 * dfHash12(id + vec2(7.3, 2.9));

    // Per-tile marble veining (shared continuous field, offset per square).
    float n1 = dfFbm2(p.xz * 1.45 + id * vec2(3.7, 2.1));
    float n2 = dfFbm2(p.xz * 4.10 + id * vec2(1.3, 5.1) + vec2(11.0, 4.0));
    float vein = smoothstep(0.50, 0.84, 0.72 * n1 + 0.28 * n2);

    vec3 darkMarble = mix(vec3(0.010, 0.013, 0.020), vec3(0.030, 0.038, 0.052), n1);
    darkMarble = mix(darkMarble, vec3(0.085, 0.095, 0.110), vein * 0.55);
    vec3 lightMarble = mix(vec3(0.42, 0.38, 0.31), vec3(0.76, 0.69, 0.56), n1);
    lightMarble = mix(lightMarble, vec3(0.26, 0.22, 0.16), vein * 0.50);

    vec3 albedo = mix(darkMarble, lightMarble, checker) * tileTone;
    float metallic = 0.0;
    float rough = mix(0.16, 0.21, checker) + 0.05 * (n2 - 0.5) + 0.07 * vein;
    albedo *= 1.0 - 0.72 * grout;
    rough = clamp(rough + 0.42 * grout + 0.06 * bevel, 0.07, 0.9);

    vec3 toLight = scene.lightPosition.xyz - p;
    float dl = length(toLight);
    vec3 L = toLight / max(dl, 1.0e-4);
    vec3 radiance = dfSpotRadianceAt(p, L);
    float ndl = max(dot(N, L), 0.0);
    float shadow = ndl > 0.0 ? dfDragonShadow(p + N * 0.02, L, dl) : 0.0;
    vec3 col = dfEvalBRDF(N, V, L, albedo, metallic, rough, radiance) * shadow;

    // Contact occlusion around the plinth foot and a dark falloff far away.
    float contactAo = 1.0 - 0.62 * exp(-max(r - 1.42, 0.0) / 0.42);
    float farFade = 1.0 - smoothstep(9.0, 17.0, r);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    col += dfAmbientDiffuse(N, albedo, metallic) * 0.85 * contactAo * farFade;
    col += dfEnvSpecular(N, V, f0, rough, metallic) * 0.65 * contactAo * farFade;
    col *= mix(1.0, 0.68, grout);
    col *= mix(1.0, 0.82, bevel * (1.0 - grout));
    return col * contactAo;
}

vec3 dfShadeDais(vec3 p, vec3 N, vec3 V) {
    float r = length(p.xz);
    float ang = atan(p.z, p.x);
    bool top = N.y > 0.72;

    float grain = dfFbm2(vec2(r * 2.3, ang * 1.35) + vec2(p.y * 2.1, 0.0));
    vec3 stone = mix(vec3(0.060, 0.075, 0.098), vec3(0.118, 0.135, 0.162), grain);
    // Carved vertical flutes on the cylindrical side and bevel.
    float flute = 0.5 + 0.5 * cos(ang * 58.0);
    float groove = top ? 0.0 : (1.0 - smoothstep(0.18, 0.58, flute));
    if (!top) {
        stone *= mix(0.64, 1.04, smoothstep(0.15, 0.85, flute));
    }
    // Fine veining across the top surface.
    float topVein = smoothstep(0.52, 0.86, dfFbm2(p.xz * 1.9 + vec2(5.3, 1.1)));
    if (top) {
        stone = mix(stone, stone * 1.55 + vec3(0.018, 0.022, 0.030), topVein);
    }

    // Brass inlay ring near the rim and an inner thin ring on the top face.
    float ring = 0.0;
    if (top) {
        float aaR = fwidth(r) * 1.2 + 1.0e-4;
        ring = 1.0 - smoothstep(0.023 - aaR, 0.023 + aaR, abs(r - 1.30));
        ring = max(ring, (1.0 - smoothstep(0.010 - aaR, 0.010 + aaR, abs(r - 0.90))) * 0.85);
    }
    vec3 albedo = mix(stone, vec3(0.76, 0.53, 0.20), ring);
    float metallic = ring;
    float rough = mix(clamp(0.34 + 0.28 * groove + 0.06 * (grain - 0.5), 0.12, 0.85), 0.20, ring);

    vec3 toLight = scene.lightPosition.xyz - p;
    float dl = length(toLight);
    vec3 L = toLight / max(dl, 1.0e-4);
    vec3 radiance = dfSpotRadianceAt(p, L);
    float ndl = max(dot(N, L), 0.0);
    float shadow = ndl > 0.0 ? dfDragonShadow(p + N * 0.022, L, dl) : 0.0;
    vec3 col = dfEvalBRDF(N, V, L, albedo, metallic, rough, radiance) * shadow;

    float ao = top ? dfSdfAo(p + N * 0.003, N) : 1.0;
    ao *= 1.0 - 0.35 * groove;
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    col += dfAmbientDiffuse(N, albedo, metallic) * ao;
    col += dfEnvSpecular(N, V, f0, rough, metallic) * ao;
    return col;
}

vec3 dragonfogShadeScene() {
    int meshKind = int(clamp(pc.specular + 0.5, 0.0, 2.0));
    int view = int(clamp(pc.metallic + 0.5, 0.0, 2.0));
    int material = int(clamp(pc.roughness + 0.5, 0.0, 2.0));
    float densityScale = max(pc.transmission, 0.0);

    // Scattering-only view: opaque surfaces become pure black silhouettes so
    // the additive fog pass shows only single-scattered spotlight radiance.
    if (view == DF_VIEW_SCATTER) {
        return vec3(0.0);
    }

    vec3 p = vWorldPosition;
    vec3 N = normalize(vNormal);
    vec3 V = normalize(scene.cameraPosition.xyz - p);
    vec3 col;
    if (meshKind == 0) {
        col = dfShadeDragon(p, N, V, material);
    } else if (meshKind == 1) {
        col = dfShadeFloor(p, N, V);
    } else {
        col = dfShadeDais(p, N, V);
    }
    if (view == DF_VIEW_NO_FOG) {
        return col;
    }
    // Absorption + out-scattering between the camera and the surface.
    return col * dfCameraTransmittance(p, densityScale, scene.skyParams.x);
}

// ---------------------------------------------------------------------------
// Additive full-screen volumetric fog pass
// ---------------------------------------------------------------------------

bool dfRayBox(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float t0, out float t1) {
    vec3 inv = 1.0 / (sign(rd) * max(abs(rd), vec3(1.0e-6)));
    vec3 a = (bmin - ro) * inv;
    vec3 b = (bmax - ro) * inv;
    vec3 lo = min(a, b);
    vec3 hi = max(a, b);
    t0 = max(max(lo.x, lo.y), lo.z);
    t1 = min(min(hi.x, hi.y), hi.z);
    return t1 > max(t0, 0.0);
}

vec3 dragonfogShadeFog() {
    int view = int(clamp(pc.specular + 0.5, 0.0, 2.0));
    if (view == DF_VIEW_NO_FOG) {
        return vec3(0.0);
    }
    float densityScale = max(pc.roughness, 0.0);
    float g = clamp(pc.emissive, -0.9, 0.9);
    int steps = int(clamp(pc.transmission, 24.0, 96.0));
    float time = scene.skyParams.x;

    vec3 ro = scene.cameraPosition.xyz;
    vec3 rd = normalize(vWorldPosition - ro);

    float tNear;
    float tFar;
    if (!dfRayBox(ro, rd, DF_FOG_BOX_MIN, DF_FOG_BOX_MAX, tNear, tFar)) {
        return vec3(0.0);
    }
    tNear = max(tNear, 0.0);
    float tHit = tFar;

    // Opaque termination: gallery floor (y = 0) and the plinth top disk.
    if (rd.y < -1.0e-4) {
        float tFloor = (0.0 - ro.y) / rd.y;
        if (tFloor > 0.0) {
            tHit = min(tHit, tFloor);
        }
        float tDais = (DF_DAIS_H - ro.y) / rd.y;
        if (tDais > 0.0 && tDais < tHit) {
            vec3 q = ro + rd * tDais;
            if (dot(q.xz, q.xz) < 1.36 * 1.36) {
                tHit = tDais;
            }
        }
    }
    // Opaque termination at the dragon's front surface (SDF sphere trace).
    float tDragon = dfDragonRayHit(ro, rd, tHit);
    if (tDragon > 0.0) {
        tHit = min(tHit, tDragon);
    }
    if (tHit <= tNear + 1.0e-3) {
        return vec3(0.0);
    }

    float dt = (tHit - tNear) / float(steps);
    // Interleaved gradient noise jitter hides step banding without animation.
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

    vec3 spotPos = scene.lightPosition.xyz;
    vec3 spotDir = dfSpotDirection();
    vec3 spotColor = scene.lightColor.rgb * dfSpotIntensity();

    vec3 scatter = vec3(0.0);
    float transmittance = 1.0;

    for (int i = 0; i < 96; ++i) {
        if (i >= steps) {
            break;
        }
        float t = tNear + (float(i) + jitter) * dt;
        vec3 p = ro + rd * t;

        vec3 toLight = spotPos - p;
        float dist2 = dot(toLight, toLight);
        float dl = sqrt(dist2);
        vec3 L = toLight / max(dl, 1.0e-4);
        float cone = smoothstep(DF_SPOT_COS_OUTER, DF_SPOT_COS_INNER, dot(-L, spotDir));
        // Detailed wisp noise is only evaluated where the spotlight can
        // scatter; the rest of the medium uses the smooth height profile.
        float relDensity = (cone > 0.0005) ? dfFogDensityRel(p, time) : dfFogDensityCheap(p);
        float sigmaT = DF_FOG_SIGMA * densityScale * relDensity;

        if (cone > 0.0005) {
            float visibility = dfDragonShadow(p, L, dl);
            if (visibility > 0.001) {
                // Forward scattering: light continuing toward the camera has
                // incoming travel (-L) aligned with the pixel ray (rd), so the
                // deflection cosine is dot(-L, -rd) = dot(L, rd).
                float phase = dfPhaseMixed(dot(L, rd), g);
                // Light-to-sample extinction approximated with the local
                // extinction (the medium thins toward the high spotlight).
                float tLight = exp(-sigmaT * dl * 0.70);
                float sigmaS = sigmaT * DF_FOG_ALBEDO;
                vec3 Li = spotColor * (cone / (dist2 + 0.30));
                scatter += transmittance * (sigmaS * Li) * (phase * visibility * tLight * dt * DF_FOG_GAIN);
            }
        }

        transmittance *= exp(-sigmaT * dt);
        if (transmittance < 0.002) {
            break;
        }
    }

    if (view == DF_VIEW_FINAL) {
        // Cheap multiple-scattering / gallery fill surrogate: low blue haze
        // that accumulates with the same path transmittance.
        scatter += DF_FOG_AMBIENT * (1.0 - transmittance);
    }
    return scatter;
}
