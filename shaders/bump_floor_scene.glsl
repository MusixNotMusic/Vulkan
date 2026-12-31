// PBRT Chapter 10.5.4 — Bump Mapping on a complex multi-tier tiled hall floor
// (included by scene.frag; MATERIAL_PBR_BUMPFLOOR_SCENE branch).
//
// Geometry: an infinite dark-slate plaza floor, an inlaid mosaic border ring
// (4.0 .. 5.4 m) and three stacked square tiled platforms:
//   Tier 1 : 8.0 m square, y 0.00 .. 0.14 (checker marble + brass inlays)
//   Tier 2 : 5.6 m rotated 45 deg, y 0.14 .. 0.28 (ornamental rosette tiles)
//   Tier 3 : 2.8 m square, y 0.28 .. 0.42 (single giant rosette medallion)
// plus brass inlay lines around the border ring. Every floor surface is
// reached by a fully orbiting camera (App: mouse drag / wheel / auto-rotate).
//
// Texture data:
//   uTexture    = 2048x2048 colour atlas, 2x2 panels of 1024x1024 tileable
//                 artwork (0 rosette, 1 marble checker, 2 border/molding,
//                 3 dark slate mosaic) with GPU mip chain
//   uAuxTexture = matching 2048x2048 RGBA data atlas:
//                 R = height (0..1) used as the BumpMap displacement
//                 G = cavity / groove occlusion (0 = flat, 1 = deep groove)
//                 B = roughness
//                 A = metallic (brass inlays / moldings)
//
// PBRT 10.5.4 bump mapping: height h(s,t) is sampled as a FloatTexture at
// (s,t), (s+du,t), (s,t+dv) with du = 0.5(|ds/dx|+|ds/dy|),
// dv = 0.5(|dt/dx|+|dt/dy|); displaced partial derivatives are
//   dpdu' = dpdu + (hu - h0) * amp / du * N
//   dpdv' = dpdv + (hv - h0) * amp / dv * N
//   N'    = normalize(cross(dpdv', dpdu'))
// Each face supplies its own tangent vectors dpdu/dpdv and height amplitude
// (tops vs vertical risers). Soft key-light shadows (ray/OBB tests against the
// three tiers) and contact AO darken grooves and ground the platforms.
//
// Push-constant field mapping:
//   textureId   = base colour atlas (aux height atlas attached via attachAuxTexture)
//   pc.specular = view: 0 Lit PBR, 1 Height debug, 2 Shading-normal debug
//   pc.roughness = bump mapping flag (> 0.5 enabled)

const float BF_PI = 3.14159265359;
const float BF_TWO_PI = 6.28318530718;

const int BF_VIEW_LIT = 0;
const int BF_VIEW_HEIGHT = 1;
const int BF_VIEW_NORMAL = 2;

const float BF_ATLAS_PANEL = 0.5;
const float BF_INSET = 0.015;

const float BF_TIER1_HALF = 4.0;
const float BF_TIER1_Y0 = 0.0;
const float BF_TIER1_Y1 = 0.14;
const float BF_TIER2_HALF = 2.8;
const float BF_TIER2_Y0 = 0.14;
const float BF_TIER2_Y1 = 0.28;
const float BF_TIER2_YAW = 0.7853981634;
const float BF_TIER3_HALF = 1.4;
const float BF_TIER3_Y0 = 0.28;
const float BF_TIER3_Y1 = 0.42;

const float BF_RING_INNER = 4.0;
const float BF_RING_OUTER = 5.4;

const vec3 BF_KEY_DIR = normalize(vec3(-0.52, 0.66, 0.54));
const vec3 BF_KEY_COLOR = vec3(1.000, 0.930, 0.820) * 3.25;
const vec3 BF_FILL_DIR = normalize(vec3(0.62, 0.40, -0.58));
const vec3 BF_FILL_COLOR = vec3(0.42, 0.56, 0.80) * 0.85;

struct BfHit {
    float t;
    vec3 p;
    vec3 n;
    int kind;   // 0 none, 1 base floor, 2 tier box
    int tier;   // 0..2 for tier boxes
    int face;   // 0 +X, 1 -X, 2 +Z, 3 -Z, 4 top
};

struct BfMap {
    int panel;
    vec2 uv;
    vec3 dpdu;
    vec3 dpdv;
    float amp;
    bool brass;
};

// ---------------------------------------------------------------------------
// Texture atlas sampling helpers
// ---------------------------------------------------------------------------

vec2 bfAtlasUv(int panel, vec2 localUv) {
    vec2 f = fract(localUv);
    vec2 inner = (f * (1.0 - 2.0 * BF_INSET) + BF_INSET) * BF_ATLAS_PANEL;
    vec2 org = vec2(float(panel & 1), float((panel >> 1) & 1)) * BF_ATLAS_PANEL;
    return org + inner;
}

vec4 bfSampleColor(int panel, vec2 localUv, vec2 duvdx, vec2 duvdy) {
    float k = BF_ATLAS_PANEL * (1.0 - 2.0 * BF_INSET);
    return textureGrad(uTexture, bfAtlasUv(panel, localUv), duvdx * k, duvdy * k);
}

vec4 bfSampleAux(int panel, vec2 localUv, vec2 duvdx, vec2 duvdy) {
    float k = BF_ATLAS_PANEL * (1.0 - 2.0 * BF_INSET);
    return textureGrad(uAuxTexture, bfAtlasUv(panel, localUv), duvdx * k, duvdy * k);
}

// ---------------------------------------------------------------------------
// Backdrop, studio environment, BRDF helpers
// ---------------------------------------------------------------------------

// Floor surrounds a dark hall; below the horizon the infinite plaza fades into
// this backdrop near the far edge.
vec3 bfBackground(vec3 rd) {
    vec3 top = vec3(0.003, 0.005, 0.012);
    vec3 horizon = vec3(0.018, 0.030, 0.045);
    float h = clamp(rd.y * 1.8 + 0.1, 0.0, 1.0);
    vec3 col = mix(horizon, top, smoothstep(0.0, 0.8, h));
    float glow = max(dot(normalize(vec3(rd.x, max(rd.y, 0.0) * 1.5, rd.z)),
                         normalize(vec3(-0.35, 0.18, -0.92))), 0.0);
    col += vec3(0.045, 0.065, 0.085) * pow(glow, 8.0);
    return col;
}

vec3 bfStudioEnv(vec3 rd) {
    vec3 d = normalize(rd);
    vec3 col = mix(vec3(0.06, 0.075, 0.10), vec3(0.22, 0.26, 0.32),
                   smoothstep(-0.15, 0.85, d.y));
    col = mix(col, vec3(0.05, 0.055, 0.065), smoothstep(0.0, -0.65, d.y));
    float k1 = dot(d, normalize(vec3(-0.48, 0.62, 0.62)));
    col += vec3(1.85, 1.72, 1.52) * smoothstep(0.82, 0.95, k1);
    col += vec3(0.85, 0.81, 0.76) * smoothstep(0.95, 0.994, k1);
    float k2 = dot(d, normalize(vec3(0.80, 0.30, -0.52)));
    col += vec3(0.55, 0.72, 1.00) * smoothstep(0.86, 0.985, k2);
    col += vec3(0.18, 0.22, 0.28) * smoothstep(0.45, 0.97, dot(d, normalize(vec3(0.05, 0.15, 0.98))));
    return col;
}

float bfD_GGX(float ndh, float a) {
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (BF_PI * d * d + 1.0e-7);
}

float bfG1(float ndx, float k) {
    return ndx / (ndx * (1.0 - k) + k + 1.0e-7);
}

vec3 bfF_Schlick(vec3 f0, float u) {
    return f0 + (vec3(1.0) - f0) * pow(clamp(1.0 - u, 0.0, 1.0), 5.0);
}

vec3 bfDirectLight(vec3 N, vec3 V, vec3 L, vec3 lightColor, vec3 base,
                   vec3 f0, float metallic, float rough, float specScale) {
    vec3 H = normalize(L + V);
    float ndl = max(dot(N, L), 0.0);
    float ndv = max(dot(N, V), 0.001);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);
    float a = max(rough * rough, 0.002);
    float D = bfD_GGX(ndh, a);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = bfG1(ndl, k) * bfG1(ndv, k);
    vec3 F = bfF_Schlick(f0, vdh);
    vec3 spec = (D * G) * F / (4.0 * ndl * ndv + 1.0e-4) * specScale;
    vec3 diffuse = (1.0 - metallic) * base / BF_PI;
    return (diffuse + spec) * lightColor * ndl;
}

vec3 bfShadePbr(vec3 base, float metallic, float rough, vec3 N, vec3 V,
                float ao, float keyVisibility) {
    vec3 f0 = mix(vec3(0.04), base, metallic);
    // Satin glazed tiles use a reduced lobe strength so opposite orbit views do
    // not white-out at grazing angles; brass inlays (metallic = 1) keep full
    // mirror reflections.
    float specScale = mix(0.18, 1.0, metallic);
    vec3 direct = bfDirectLight(N, V, BF_KEY_DIR, BF_KEY_COLOR, base, f0, metallic, rough, specScale) * keyVisibility;
    vec3 fill = bfDirectLight(N, V, BF_FILL_DIR, BF_FILL_COLOR, base, f0, metallic, rough, specScale);
    vec3 ambLight = mix(vec3(0.070, 0.085, 0.105), vec3(0.24, 0.27, 0.31),
                        clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 ambient = (1.0 - metallic) * base * ambLight;
    vec3 R = reflect(-V, N);
    float ndv = max(dot(N, V), 0.001);
    // Roughness-aware Fresnel keeps grazing-angle glaze reflections from
    // washing out the whole floor while brass inlays stay mirror-like.
    vec3 fEnv = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(clamp(1.0 - ndv, 0.0, 1.0), 5.0);
    vec3 env = bfStudioEnv(R) * fEnv * mix(0.16, 1.0, metallic);
    return direct + fill + (ambient + env) * ao;
}

// ---------------------------------------------------------------------------
// Geometry: floor plane + three oriented tiled platforms
// ---------------------------------------------------------------------------

vec3 bfRotY(vec3 p, float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
}

void bfTierParams(int tier, out float halfXZ, out float y0, out float y1, out float yaw) {
    if (tier == 0) {
        halfXZ = BF_TIER1_HALF;
        y0 = BF_TIER1_Y0;
        y1 = BF_TIER1_Y1;
        yaw = 0.0;
    } else if (tier == 1) {
        halfXZ = BF_TIER2_HALF;
        y0 = BF_TIER2_Y0;
        y1 = BF_TIER2_Y1;
        yaw = BF_TIER2_YAW;
    } else {
        halfXZ = BF_TIER3_HALF;
        y0 = BF_TIER3_Y0;
        y1 = BF_TIER3_Y1;
        yaw = 0.0;
    }
}

bool bfIntersectTierBox(vec3 ro, vec3 rd, int tier,
                        out float tOut, out vec3 nOut, out int faceOut) {
    float halfXZ;
    float y0;
    float y1;
    float yaw;
    bfTierParams(tier, halfXZ, y0, y1, yaw);

    vec3 center = vec3(0.0, (y0 + y1) * 0.5, 0.0);
    vec3 halfExt = vec3(halfXZ, (y1 - y0) * 0.5, halfXZ);
    vec3 lo = bfRotY(ro - center, -yaw);
    vec3 ld = bfRotY(rd, -yaw);
    vec3 invD = vec3(
        abs(ld.x) > 1.0e-8 ? 1.0 / ld.x : 1.0e8,
        abs(ld.y) > 1.0e-8 ? 1.0 / ld.y : 1.0e8,
        abs(ld.z) > 1.0e-8 ? 1.0 / ld.z : 1.0e8);
    vec3 ta = (-halfExt - lo) * invD;
    vec3 tb = (halfExt - lo) * invD;
    vec3 tsmall = min(ta, tb);
    vec3 tbig = max(ta, tb);
    float tNear = max(max(tsmall.x, tsmall.y), tsmall.z);
    float tFar = min(min(tbig.x, tbig.y), tbig.z);
    if (tNear > tFar || tNear <= 1.0e-4) {
        tOut = 0.0;
        nOut = vec3(0.0, 1.0, 0.0);
        faceOut = 0;
        return false;
    }

    vec3 ln;
    if (tNear == tsmall.x) {
        ln = vec3(ld.x > 0.0 ? -1.0 : 1.0, 0.0, 0.0);
    } else if (tNear == tsmall.y) {
        ln = vec3(0.0, ld.y > 0.0 ? -1.0 : 1.0, 0.0);
    } else {
        ln = vec3(0.0, 0.0, ld.z > 0.0 ? -1.0 : 1.0);
    }

    int face;
    if (ln.y > 0.5) {
        face = 4;
    } else if (abs(ln.x) > 0.5) {
        face = ln.x > 0.0 ? 0 : 1;
    } else {
        face = ln.z > 0.0 ? 2 : 3;
    }

    tOut = tNear;
    nOut = normalize(bfRotY(ln, yaw));
    faceOut = face;
    return true;
}

bool bfOccluded(vec3 ro, vec3 rd) {
    for (int tier = 0; tier < 3; ++tier) {
        float t;
        vec3 n;
        int face;
        if (bfIntersectTierBox(ro, rd, tier, t, n, face)) {
            return true;
        }
    }
    return false;
}

void bfTraceScene(vec3 ro, vec3 rd, out BfHit hit) {
    hit.t = 1.0e20;
    hit.p = vec3(0.0);
    hit.n = vec3(0.0, 1.0, 0.0);
    hit.kind = 0;
    hit.tier = -1;
    hit.face = 4;

    if (rd.y < -1.0e-6) {
        float t = -ro.y / rd.y;
        if (t > 1.0e-4) {
            hit.t = t;
            hit.kind = 1;
            hit.p = ro + rd * t;
            hit.n = vec3(0.0, 1.0, 0.0);
        }
    }
    for (int tier = 0; tier < 3; ++tier) {
        float t;
        vec3 n;
        int face;
        if (bfIntersectTierBox(ro, rd, tier, t, n, face) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.kind = 2;
            hit.tier = tier;
            hit.face = face;
        }
    }
}

// ---------------------------------------------------------------------------
// Surface parameterisation: panel, (s,t), tangent vectors and bump amplitude
// ---------------------------------------------------------------------------

void bfSurfaceMap(BfHit hit, vec3 p, out BfMap m) {
    m.brass = false;
    m.amp = 0.0;

    if (hit.kind == 1) {
        // Base floor: border ring (panel 2) inside 4.0..5.4 m, dark slate
        // mosaic (panel 3) outside, with a polished brass inlay line at 5.4 m
        // and another at 4.10 m next to the first platform.
        float ring = max(abs(p.x), abs(p.z));
        m.brass = (abs(ring - BF_RING_OUTER) < 0.040) || (abs(ring - 4.10) < 0.024);
        if (ring <= BF_RING_OUTER && ring >= BF_RING_INNER) {
            float S = 0.65;
            m.panel = 2;
            m.uv = vec2(p.x * S + 0.13, p.z * S + 0.07);
            m.dpdu = vec3(1.0 / S, 0.0, 0.0);
            m.dpdv = vec3(0.0, 0.0, 1.0 / S);
            m.amp = 0.060;
        } else {
            float S = 0.55;
            m.panel = 3;
            m.uv = vec2(p.x * S + 0.17, p.z * S + 0.23);
            m.dpdu = vec3(1.0 / S, 0.0, 0.0);
            m.dpdv = vec3(0.0, 0.0, 1.0 / S);
            m.amp = 0.055;
        }
        if (m.brass) {
            m.amp = 0.0;
        }
        return;
    }

    float halfXZ;
    float y0;
    float y1;
    float yaw;
    bfTierParams(hit.tier, halfXZ, y0, y1, yaw);
    vec3 lp = bfRotY(p - vec3(0.0, (y0 + y1) * 0.5, 0.0), -yaw);
    vec3 Lx = vec3(cos(yaw), 0.0, -sin(yaw));
    vec3 Lz = vec3(sin(yaw), 0.0, cos(yaw));

    if (hit.face == 4) {
        // Top faces.
        if (hit.tier == 0) {
            // Tier 1: marble checker tile (panel 1), 2 m tile period.
            float S = 0.50;
            m.panel = 1;
            m.uv = vec2(lp.x * S + 0.5, lp.z * S + 0.5);
            m.dpdu = Lx / S;
            m.dpdv = Lz / S;
            m.amp = 0.066;
        } else if (hit.tier == 1) {
            // Tier 2: ornamental rosette tiles (panel 0), 1.43 m tile period.
            float S = 0.70;
            m.panel = 0;
            m.uv = vec2(lp.x * S + 0.5, lp.z * S + 0.5);
            m.dpdu = Lx / S;
            m.dpdv = Lz / S;
            m.amp = 0.084;
        } else {
            // Tier 3: one giant rosette medallion across 2.8 m.
            float halfSize = BF_TIER3_HALF;
            m.panel = 0;
            m.uv = vec2(lp.x / (2.0 * halfSize) + 0.5, lp.z / (2.0 * halfSize) + 0.5);
            m.dpdu = Lx * (2.0 * halfSize);
            m.dpdv = Lz * (2.0 * halfSize);
            m.amp = 0.148;
        }
        return;
    }

    // Vertical risers: ornamental border / molding strip (panel 2).
    const float SH = 0.65;
    const float SV = 6.5;
    float coord;
    vec3 nu;
    if (hit.face == 0) {          // +X local face
        coord = lp.z;
        nu = Lz;
    } else if (hit.face == 1) {   // -X local face
        coord = -lp.z;
        nu = -Lz;
    } else if (hit.face == 2) {   // +Z local face
        coord = -lp.x;
        nu = -Lx;
    } else {                      // -Z local face
        coord = lp.x;
        nu = Lx;
    }
    m.panel = 2;
    m.uv = vec2(coord * SH + 0.11, p.y * SV + 0.05);
    m.dpdu = nu / SH;
    m.dpdv = vec3(0.0, 1.0 / SV, 0.0);
    m.amp = 0.025;
}

// ---------------------------------------------------------------------------
// Shading sample
// ---------------------------------------------------------------------------

vec3 bfRayDir(vec2 uv) {
    vec4 world = scene.inverseViewProj * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(world.xyz / world.w - scene.cameraPosition.xyz);
}

bool bfNeighborPoint(vec3 ro, vec3 dirN, BfHit hit, out vec3 pOut) {
    pOut = hit.p;
    float denom = dot(hit.n, dirN);
    if (abs(denom) < 1.0e-4) {
        return false;
    }
    float tN = dot(hit.n, hit.p - ro) / denom;
    if (tN <= 0.0) {
        return false;
    }
    vec3 dp = ro + dirN * tN - hit.p;
    float len = length(dp);
    if (len > 8.0) {
        dp *= 8.0 / len;
    }
    pOut = hit.p + dp;
    return true;
}

float bfContactAo(BfHit hit, vec3 p) {
    if (hit.kind == 1) {
        float ring = max(abs(p.x), abs(p.z));
        return mix(0.50, 1.0, smoothstep(BF_RING_INNER, BF_RING_INNER + 0.48, ring));
    }
    if (hit.tier == 0) {
        // Tier 1 top: contact occlusion around Tier 2 footprint (rotated 45 deg).
        vec3 lp = bfRotY(p, -BF_TIER2_YAW);
        float sd = max(abs(lp.x), abs(lp.z)) - BF_TIER2_HALF;
        return mix(0.52, 1.0, smoothstep(0.0, 0.45, sd));
    }
    if (hit.tier == 1) {
        // Tier 2 top: contact occlusion around Tier 3 footprint.
        float sd = max(abs(p.x), abs(p.z)) - BF_TIER3_HALF;
        return mix(0.55, 1.0, smoothstep(0.0, 0.36, sd));
    }
    return 1.0;
}

// Soft key-light shadow: 4 fixed taps over a small light disk, ray/OBB tests
// against all three platforms.
float bfSoftShadow(vec3 p, vec3 n) {
    vec3 ro = p + n * 0.006;
    vec3 upRef = abs(BF_KEY_DIR.y) < 0.98 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t1 = normalize(cross(BF_KEY_DIR, upRef));
    vec3 t2 = cross(BF_KEY_DIR, t1);
    const vec2 taps[4] = vec2[4](
        vec2(0.055, 0.0),
        vec2(-0.028, 0.048),
        vec2(-0.028, -0.048),
        vec2(0.0, 0.0));
    float vis = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec3 dir = normalize(BF_KEY_DIR + t1 * taps[i].x + t2 * taps[i].y);
        if (!bfOccluded(ro, dir)) {
            vis += 0.25;
        }
    }
    return vis;
}

vec3 bfShadeSample(vec2 suv, int viewMode, bool bumpOn, vec2 screenDx, vec2 screenDy) {
    vec3 ro = scene.cameraPosition.xyz;
    vec2 cuv = clamp(suv, vec2(0.0), vec2(1.0));
    vec3 rd = bfRayDir(cuv);

    BfHit hit;
    bfTraceScene(ro, rd, hit);
    if (hit.kind == 0) {
        return bfBackground(rd);
    }

    BfMap map;
    bfSurfaceMap(hit, hit.p, map);

    // Neighbor-pixel UV derivatives (PBRT 10.1 surface differentials).
    vec2 duvdx = vec2(0.04, 0.0);
    vec2 duvdy = vec2(0.0, 0.04);
    vec3 pnx;
    vec3 pny;
    vec3 rdX = bfRayDir(clamp(cuv + screenDx, vec2(0.0), vec2(1.0)));
    vec3 rdY = bfRayDir(clamp(cuv + screenDy, vec2(0.0), vec2(1.0)));
    if (bfNeighborPoint(ro, rdX, hit, pnx)) {
        BfMap mx;
        bfSurfaceMap(hit, pnx, mx);
        duvdx = mx.uv - map.uv;
    }
    if (bfNeighborPoint(ro, rdY, hit, pny)) {
        BfMap my;
        bfSurfaceMap(hit, pny, my);
        duvdy = my.uv - map.uv;
    }

    vec4 aux0 = vec4(0.0);
    vec3 baseCol = vec3(0.74, 0.46, 0.10);
    float rough = 0.16;
    float metallic = 1.0;
    vec3 Nshade = hit.n;
    float height0 = 1.0;

    if (!map.brass) {
        vec4 color = bfSampleColor(map.panel, map.uv, duvdx, duvdy);
        aux0 = bfSampleAux(map.panel, map.uv, duvdx, duvdy);
        baseCol = color.rgb;
        rough = clamp(aux0.b, 0.06, 1.0);
        metallic = clamp(aux0.a, 0.0, 1.0);
        height0 = aux0.r;

        if (bumpOn && map.amp > 0.0) {
            // PBRT 10.5.4 forward-difference bump mapping.
            float du = 0.5 * (abs(duvdx.x) + abs(duvdy.x));
            float dv = 0.5 * (abs(duvdx.y) + abs(duvdy.y));
            du = clamp(du, 0.0005, 0.035);
            dv = clamp(dv, 0.0005, 0.035);
            float hu = bfSampleAux(map.panel, map.uv + vec2(du, 0.0), duvdx, duvdy).r;
            float hv = bfSampleAux(map.panel, map.uv + vec2(0.0, dv), duvdx, duvdy).r;
            vec3 dpduP = map.dpdu + (((hu - height0) * map.amp) / du) * hit.n;
            vec3 dpdvP = map.dpdv + (((hv - height0) * map.amp) / dv) * hit.n;
            Nshade = normalize(cross(dpdvP, dpduP));
        }
    }

    if (viewMode == BF_VIEW_HEIGHT) {
        float hn = clamp((height0 - 0.10) / 0.72, 0.0, 1.0);
        hn = pow(hn, 1.8);
        vec3 hc = map.brass ? vec3(1.0) : vec3(0.02 + 0.88 * hn);
        float fog = smoothstep(13.0, 30.0, length(hit.p.xz));
        return mix(hc, bfBackground(rd), fog);
    }
    if (viewMode == BF_VIEW_NORMAL) {
        // Tangent-style false-colour encoding: R = N.x tilt, G = N.z tilt,
        // B = up component; flat floors appear lavender-blue and bump relief
        // shows as red / green / cyan fringes along every bevel and groove.
        vec3 enc = vec3(0.5 + 0.90 * Nshade.x, 0.5 + 0.90 * Nshade.z, 0.5 + 0.55 * Nshade.y);
        vec3 nc = clamp(enc, 0.0, 1.0) * 0.42;
        float fog = smoothstep(13.0, 30.0, length(hit.p.xz));
        return mix(nc, bfBackground(rd), fog);
    }

    // Cavity occlusion / grime modulation from the aux G channel.
    float cavity = map.brass ? 0.0 : clamp(aux0.g, 0.0, 1.0);
    baseCol *= 1.0 - 0.34 * cavity;
    float ao = bfContactAo(hit, hit.p) * (1.0 - 0.42 * cavity);
    float visibility = bfSoftShadow(hit.p, hit.n);

    vec3 V = normalize(ro - hit.p);
    vec3 col = bfShadePbr(baseCol, metallic, rough, Nshade, V, ao, visibility);

    // Far plaza fades into the dark hall backdrop.
    float fog = smoothstep(13.0, 30.0, length(hit.p.xz));
    return mix(col, bfBackground(rd), fog);
}

vec3 bumpfloorShadeScene() {
    int viewMode = int(clamp(pc.specular + 0.5, 0.0, 2.0));
    bool bumpOn = pc.roughness > 0.5;
    vec2 uv = clamp(vUV, vec2(0.0), vec2(1.0));
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);

    // 2x2 rotated-grid supersampling for clean ray-traced edges.
    const vec2 offs[4] = vec2[4](
        vec2(-0.375, -0.125),
        vec2(0.125, -0.375),
        vec2(0.375, 0.125),
        vec2(-0.125, 0.375));
    vec3 acc = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec2 suv = clamp(uv + dx * offs[i].x + dy * offs[i].y, vec2(0.0), vec2(1.0));
        acc += bfShadeSample(suv, viewMode, bumpOn, dx, dy);
    }
    return acc * 0.25;
}
