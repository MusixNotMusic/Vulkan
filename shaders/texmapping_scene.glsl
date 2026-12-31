// PBRT Chapter 10 — texture coordinate generation with four distinct scenes
// (included by scene.frag; MATERIAL_PBR_TEXMAPPING_SCENE branch).
//
// Each scene has its own object, material and texture asset packed into one
// 2048x2048 dynamic atlas (wood | brushed metal / porcelain | 6 face tiles):
//   0 UVMapping          : yaw-rotated ceramic cube; each of the six faces
//                          samples a different tile from the 3x2 face atlas
//                          through explicit per-face 0..1 UVs.
//   1 PlanarMapping      : blue-and-white porcelain vase (analytic SDF lathe
//                          shape) with a floral medallion projected along -Z
//                          onto the XY plane: u = 0.5 + x/(2S),
//                          v = 0.5 - (y-CY)/(2S).
//   2 SphericalMapping   : polished walnut wood sphere; spherical coordinates
//                          theta = acos(y/r), phi = atan(x, z),
//                          u = fract(phi/2pi + 0.5), v = theta/pi.
//   3 CylindricalMapping : complex octagonal moka pot (boiler, band, upper
//                          chamber, rim, lid, knob, handle, spout and brass
//                          safety valve); brushed stainless steel is wrapped
//                          by cylindrical mapping u = fract(phi/2pi + 0.5),
//                          v = (yTop - y) / height (handle/knob/valve use
//                          dark plastic / dark metal / brass materials).
//
// Texture footprints come from neighbor-pixel rays intersected with the local
// tangent plane at the primary hit (PBRT surface differentials) and are passed
// to textureGrad, so compressed footprints on the vase, wood sphere and moka
// pot pick coarser mips cleanly. The whole scene is rendered with 2x2 rotated-
// grid supersampling because the geometry is ray traced in a full-screen pass.
//
// Field mapping:
//   textureId = 2048x2048 RGBA8 atlas texture (mips enabled, repeat sampler)
//   pc.specular = scene 0..3 (UV / Planar / Spherical / Cylindrical)

const float TM_PI = 3.14159265359;
const float TM_TWO_PI = 6.28318530718;

const float TM_PEDESTAL_RADIUS = 0.92;
const float TM_PEDESTAL_HEIGHT = 0.16;

// Atlas panels: rect = (x0, y0, width, height) in normalized atlas UV with a
// 4 px inset so bilinear / mip filtering never bleeds into neighboring panels.
const vec4 TM_RECT_WOOD = vec4(4.0 / 2048.0, 4.0 / 2048.0, 2040.0 / 2048.0, 1016.0 / 2048.0);
const vec4 TM_RECT_METAL = vec4(1028.0 / 2048.0, 1028.0 / 2048.0, 1016.0 / 2048.0, 328.0 / 2048.0);
const vec4 TM_RECT_PORCELAIN = vec4(4.0 / 2048.0, 1028.0 / 2048.0, 1016.0 / 2048.0, 1016.0 / 2048.0);

vec4 tmTileRect(int idx) {
    int col = idx % 3;
    int row = idx / 3;
    float px = 1040.0 + float(col) * 336.0 + 4.0;
    float py = 1372.0 + float(row) * 344.0 + 4.0;
    float sz = 312.0;
    return vec4(px / 2048.0, py / 2048.0, sz / 2048.0, sz / 2048.0);
}

vec2 tmRectUv(vec4 rect, vec2 uv) {
    return rect.xy + uv * rect.zw;
}

vec2 tmRectDiff(vec4 rect, vec2 duv) {
    return duv * rect.zw;
}

// Scene 0 constants: art-deco UV cube.
const vec3 TM_CUBE_CENTER = vec3(0.0, 0.73, 0.0);
const float TM_CUBE_HALF = 0.57;
const float TM_CUBE_YAW = 0.56;

// Scene 1 constants: planar-projected porcelain vase (scaled 1.15x around base).
const float TM_PLANAR_SCALE = 0.65;
const float TM_PLANAR_CY = 0.815;

// Scene 2 constants: spherical-mapped wood sphere.
const vec3 TM_SPHERE_CENTER = vec3(0.0, 0.84, 0.0);
const float TM_SPHERE_RADIUS = 0.68;

// Scene 3 constants: cylindrical-mapped moka pot.
const float TM_MOKA_UV_BOTTOM = 0.15;
const float TM_MOKA_UV_TOP = 1.31;
const vec4 TM_FR_BOILER = vec4(0.160, 0.650, 0.365, 0.290);
const vec4 TM_FR_BAND = vec4(0.635, 0.700, 0.280, 0.280);
const vec4 TM_FR_UPPER = vec4(0.690, 1.030, 0.262, 0.388);
const vec4 TM_FR_RIM = vec4(0.992, 1.035, 0.400, 0.404);
const vec4 TM_FR_LID = vec4(1.030, 1.145, 0.404, 0.175);
const vec4 TM_FR_KNOB_BASE = vec4(1.130, 1.175, 0.102, 0.086);
const vec4 TM_FR_KNOB = vec4(1.160, 1.285, 0.080, 0.058);

const int TM_MAT_NONE = 0;
const int TM_MAT_TILE = 1;
const int TM_MAT_WOOD = 2;
const int TM_MAT_PORCELAIN = 3;
const int TM_MAT_STEEL = 4;
const int TM_MAT_DARK = 5;
const int TM_MAT_PLASTIC = 6;
const int TM_MAT_BRASS = 7;

const int TM_KIND_NONE = 0;
const int TM_KIND_FLOOR = 1;
const int TM_KIND_PEDESTAL = 2;
const int TM_KIND_OBJECT = 3;

const vec3 TM_LIGHT_DIR = normalize(vec3(-0.42, 0.84, 0.50));
const vec3 TM_KEY_LIGHT = vec3(1.000, 0.960, 0.900) * 4.0;

struct TmHit {
    float t;
    vec3 p;
    vec3 n;
    int kind;
    int mat;
    int face;
    int sub;
    vec3 localP;
};

// ---------------------------------------------------------------------------
// Shared studio backdrop / floor / pedestal
// ---------------------------------------------------------------------------

vec3 tmBackground(vec3 rd) {
    vec3 top = vec3(0.0025, 0.0045, 0.0105);
    vec3 horizon = vec3(0.0090, 0.0160, 0.0230);
    float h = clamp(rd.y * 1.9, 0.0, 1.0);
    vec3 col = mix(horizon, top, smoothstep(0.0, 0.7, h));
    float glow = max(dot(normalize(vec3(rd.x, rd.y * 1.4, rd.z)), vec3(0.0, -0.05, -1.0)), 0.0);
    col += vec3(0.034, 0.052, 0.064) * pow(glow, 10.0);
    col += vec3(0.007, 0.011, 0.015) * pow(glow, 2.0);
    return col;
}

vec3 tmShadeFloor(vec3 p, vec3 bg) {
    float dist = length(p.xz);
    vec2 cell = p.xz;
    int ix = int(floor(cell.x));
    int iz = int(floor(cell.y));
    int parity = (ix + iz) & 1;
    vec3 base = (parity == 0) ? vec3(0.013, 0.018, 0.027) : vec3(0.020, 0.027, 0.039);
    vec2 f = abs(fract(cell) - 0.5);
    float line = smoothstep(0.475, 0.495, max(f.x, f.y));
    base += vec3(0.010, 0.014, 0.019) * line;

    float ndl = max(TM_LIGHT_DIR.y, 0.0);
    base *= 0.52 + 0.55 * ndl;

    float pedDist = length(p.xz);
    float contact = 1.0 - smoothstep(TM_PEDESTAL_RADIUS * 0.85, TM_PEDESTAL_RADIUS * 2.6, pedDist);
    base *= 1.0 - 0.62 * contact * contact;

    float fade = smoothstep(4.5, 13.0, dist);
    return mix(base, bg, fade);
}

vec3 tmShadePedestal(vec3 p, vec3 n, int sub) {
    float ndl = max(dot(n, TM_LIGHT_DIR), 0.0);
    vec3 base = (sub == 0) ? vec3(0.038, 0.048, 0.065) : vec3(0.048, 0.060, 0.078);
    vec3 col = base * (0.42 + 0.72 * ndl);
    if (sub == 1) {
        float r = length(p.xz);
        float ao = 1.0 - 0.42 * (1.0 - smoothstep(0.45, 0.84, r));
        col *= ao;
        float rim = smoothstep(TM_PEDESTAL_RADIUS - 0.045, TM_PEDESTAL_RADIUS - 0.015, r);
        col = mix(col, vec3(0.24, 0.20, 0.12) * (0.55 + 0.45 * ndl), rim * 0.75);
    }
    return col;
}

// Analytic studio environment used for glossy / metallic reflections only
// (camera rays keep the dark backdrop above).
vec3 tmStudioEnv(vec3 rd) {
    vec3 d = normalize(rd);
    float y = d.y;
    // Neutral gray-blue studio room so steel facets read as silver, not brown.
    vec3 col = mix(vec3(0.10, 0.115, 0.140), vec3(0.30, 0.34, 0.40), smoothstep(-0.15, 0.85, y));
    col = mix(col, vec3(0.13, 0.14, 0.16), smoothstep(0.0, -0.60, y));

    // Warm-white key soft box upper-left-front.
    vec3 k1 = normalize(vec3(-0.42, 0.66, 0.62));
    float c1 = dot(d, k1);
    col += vec3(2.90, 2.78, 2.60) * smoothstep(0.82, 0.95, c1);
    col += vec3(1.60, 1.52, 1.42) * smoothstep(0.95, 0.994, c1);

    // Large cool front panel: satin sheen on front-facing steel facets.
    col += vec3(0.23, 0.27, 0.33) * smoothstep(0.45, 0.97, dot(d, normalize(vec3(0.10, 0.08, 0.99))));

    // Tall cool strip on the right and softer warm strip on the left.
    col += vec3(0.85, 1.15, 1.55) * smoothstep(0.84, 0.98, dot(d, normalize(vec3(0.86, 0.12, 0.50))));
    col += vec3(0.65, 0.45, 0.24) * smoothstep(0.86, 0.985, dot(d, normalize(vec3(-0.88, 0.10, 0.46))));

    // Overhead strip.
    col += vec3(0.40, 0.44, 0.52) * smoothstep(0.78, 0.97, dot(d, normalize(vec3(0.05, 0.98, 0.18))));
    return col;
}

// ---------------------------------------------------------------------------
// Shared BRDF helpers
// ---------------------------------------------------------------------------

float tmD_GGX(float ndh, float a) {
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (TM_PI * d * d + 1.0e-7);
}

float tmG1(float ndx, float k) {
    return ndx / (ndx * (1.0 - k) + k + 1.0e-7);
}

vec3 tmF_Schlick(vec3 f0, float u) {
    return f0 + (vec3(1.0) - f0) * pow(clamp(1.0 - u, 0.0, 1.0), 5.0);
}

vec3 tmShadePbr(vec3 base, float metallic, float roughness, float envStrength,
                float f0Dielectric, vec3 nIn, vec3 vIn, float ao) {
    vec3 N = normalize(nIn);
    vec3 V = normalize(vIn);
    vec3 L = TM_LIGHT_DIR;
    vec3 H = normalize(L + V);
    float ndl = max(dot(N, L), 0.0);
    float ndv = max(dot(N, V), 0.001);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);

    vec3 f0 = mix(vec3(f0Dielectric), base, metallic);
    float r = clamp(roughness, 0.04, 1.0);
    float a = r * r;
    float D = tmD_GGX(ndh, a);
    float k = (r + 1.0) * (r + 1.0) / 8.0;
    float G = tmG1(ndl, k) * tmG1(ndv, k);
    vec3 F = tmF_Schlick(f0, vdh);
    vec3 spec = (D * G) * F / (4.0 * ndl * ndv + 1.0e-4);

    vec3 diffuse = (1.0 - metallic) * base / TM_PI;
    vec3 direct = (diffuse + spec) * TM_KEY_LIGHT * ndl;

    vec3 ambLight = mix(vec3(0.020, 0.024, 0.030), vec3(0.14, 0.17, 0.21),
                        clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 ambient = (1.0 - metallic) * base * ambLight;

    vec3 Lf = normalize(vec3(0.70, 0.22, 0.65));
    vec3 fill = (1.0 - metallic) * base * vec3(0.16, 0.20, 0.28) * max(dot(N, Lf), 0.0);

    vec3 R = reflect(-V, N);
    vec3 env = tmStudioEnv(R);
    vec3 Fenv = tmF_Schlick(f0, ndv);
    vec3 refl = env * Fenv * envStrength;

    return (direct + ambient + fill + refl) * ao;
}

// ---------------------------------------------------------------------------
// Shared analytic intersections (pedestal, sphere, cube)
// ---------------------------------------------------------------------------

bool tmIntersectCylinder(vec3 ro, vec3 rd, float radius, float y0, float y1,
                         out float tOut, out vec3 nOut, out int subOut) {
    float bestT = 1.0e20;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestSub = -1;

    float a = rd.x * rd.x + rd.z * rd.z;
    if (a > 1.0e-8) {
        float b = 2.0 * (ro.x * rd.x + ro.z * rd.z);
        float c = ro.x * ro.x + ro.z * ro.z - radius * radius;
        float disc = b * b - 4.0 * a * c;
        if (disc > 0.0) {
            float s = sqrt(disc);
            float t0 = (-b - s) / (2.0 * a);
            float t1 = (-b + s) / (2.0 * a);
            for (int k = 0; k < 2; ++k) {
                float t = (k == 0) ? t0 : t1;
                if (t > 1.0e-4 && t < bestT) {
                    float y = ro.y + rd.y * t;
                    if (y >= y0 && y <= y1) {
                        float px = ro.x + rd.x * t;
                        float pz = ro.z + rd.z * t;
                        vec3 n = normalize(vec3(px, 0.0, pz));
                        if (dot(n, rd) > 0.0) {
                            n = -n;
                        }
                        bestT = t;
                        bestN = n;
                        bestSub = 0;
                        break;
                    }
                }
            }
        }
    }

    if (rd.y < -1.0e-6) {
        float t = (y1 - ro.y) / rd.y;
        if (t > 1.0e-4 && t < bestT) {
            float px = ro.x + rd.x * t;
            float pz = ro.z + rd.z * t;
            if (px * px + pz * pz <= radius * radius) {
                bestT = t;
                bestN = vec3(0.0, 1.0, 0.0);
                bestSub = 1;
            }
        }
    }
    if (rd.y > 1.0e-6) {
        float t = (y0 - ro.y) / rd.y;
        if (t > 1.0e-4 && t < bestT) {
            float px = ro.x + rd.x * t;
            float pz = ro.z + rd.z * t;
            if (px * px + pz * pz <= radius * radius) {
                bestT = t;
                bestN = vec3(0.0, -1.0, 0.0);
                bestSub = 2;
            }
        }
    }

    if (bestSub < 0) {
        return false;
    }
    tOut = bestT;
    nOut = bestN;
    subOut = bestSub;
    return true;
}

bool tmIntersectSphere(vec3 ro, vec3 rd, vec3 center, float radius,
                       out float tOut, out vec3 nOut) {
    vec3 oc = ro - center;
    float b = dot(oc, rd);
    float c = dot(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc <= 0.0) {
        return false;
    }
    float s = sqrt(disc);
    float t = -b - s;
    if (t <= 1.0e-4) {
        t = -b + s;
    }
    if (t <= 1.0e-4) {
        return false;
    }
    tOut = t;
    nOut = normalize(ro + rd * t - center);
    return true;
}

vec3 tmRotateY(vec3 p, float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
}

// Rotated cube (UVMapping). face: 0=+Z, 1=-Z, 2=+X, 3=-X, 4=+Y, 5=-Y.
bool tmIntersectCube(vec3 ro, vec3 rd, out float tOut, out vec3 nOut,
                     out vec3 localPOut, out int faceOut) {
    const float h = TM_CUBE_HALF;
    vec3 localO = tmRotateY(ro - TM_CUBE_CENTER, -TM_CUBE_YAW);
    vec3 localD = tmRotateY(rd, -TM_CUBE_YAW);
    vec3 invD = vec3(
        abs(localD.x) > 1.0e-8 ? 1.0 / localD.x : 1.0e8,
        abs(localD.y) > 1.0e-8 ? 1.0 / localD.y : 1.0e8,
        abs(localD.z) > 1.0e-8 ? 1.0 / localD.z : 1.0e8);
    vec3 ta = (vec3(-h) - localO) * invD;
    vec3 tb = (vec3(h) - localO) * invD;
    vec3 tsmall = min(ta, tb);
    vec3 tbig = max(ta, tb);
    float tNear = max(max(tsmall.x, tsmall.y), tsmall.z);
    float tFar = min(min(tbig.x, tbig.y), tbig.z);
    if (tNear > tFar || tNear <= 1.0e-4) {
        return false;
    }

    vec3 lp = localO + localD * tNear;
    vec3 nl;
    int face;
    if (tNear == tsmall.x) {
        if (localD.x > 0.0) {
            nl = vec3(-1.0, 0.0, 0.0);
            face = 3;
        } else {
            nl = vec3(1.0, 0.0, 0.0);
            face = 2;
        }
    } else if (tNear == tsmall.y) {
        if (localD.y > 0.0) {
            nl = vec3(0.0, -1.0, 0.0);
            face = 5;
        } else {
            nl = vec3(0.0, 1.0, 0.0);
            face = 4;
        }
    } else {
        if (localD.z > 0.0) {
            nl = vec3(0.0, 0.0, -1.0);
            face = 1;
        } else {
            nl = vec3(0.0, 0.0, 1.0);
            face = 0;
        }
    }

    tOut = tNear;
    nOut = normalize(tmRotateY(nl, TM_CUBE_YAW));
    localPOut = lp;
    faceOut = face;
    return true;
}

vec2 tmCubeUv(vec3 lp, int face) {
    const float h = TM_CUBE_HALF;
    if (face == 0) {          // +Z front
        return vec2(0.5 + lp.x / (2.0 * h), 0.5 - lp.y / (2.0 * h));
    } else if (face == 1) {   // -Z back
        return vec2(0.5 - lp.x / (2.0 * h), 0.5 - lp.y / (2.0 * h));
    } else if (face == 2) {   // +X right
        return vec2(0.5 - lp.z / (2.0 * h), 0.5 - lp.y / (2.0 * h));
    } else if (face == 3) {   // -X left
        return vec2(0.5 + lp.z / (2.0 * h), 0.5 - lp.y / (2.0 * h));
    } else if (face == 4) {   // +Y top
        return vec2(0.5 + lp.x / (2.0 * h), 0.5 + lp.z / (2.0 * h));
    }
    return vec2(0.5 + lp.x / (2.0 * h), 0.5 - lp.z / (2.0 * h));  // -Y bottom
}

int tmCubeTile(int face) {
    if (face == 0) return 0;  // front: coral sunburst
    if (face == 1) return 3;  // back: target
    if (face == 2) return 1;  // +X: teal lattice
    if (face == 3) return 5;  // -X: mosaic
    if (face == 4) return 2;  // top: chevrons
    return 4;                 // bottom: diagonal stripes
}

// ---------------------------------------------------------------------------
// Scene 1: porcelain vase SDF + ray marching (PlanarMapping)
// ---------------------------------------------------------------------------

float tmSdEllipsoid(vec3 p, vec3 c, vec3 r) {
    vec3 q = (p - c) / r;
    float k0 = length(q);
    float k1 = length(q / r);
    return k0 * (k0 - 1.0) / max(k1, 1.0e-6);
}

float tmSdCappedCylY(vec3 p, float y0, float y1, float r) {
    float cy = (y0 + y1) * 0.5;
    float hh = (y1 - y0) * 0.5;
    vec2 d = vec2(length(p.xz) - r, abs(p.y - cy) - hh);
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
}

float tmSmin(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

float tmSmax(float a, float b, float k) {
    return -tmSmin(-a, -b, k);
}

float tmVaseSdf(vec3 p) {
    // Design in a 1.14 m tall local space, then scale 1.15x around the base
    // (y = 0.16) so the vase fills the studio frame like the wood sphere.
    const float baseY = 0.16;
    const float scale = 1.15;
    vec3 q = vec3(p.x / scale, baseY + (p.y - baseY) / scale, p.z / scale);

    float d = tmSdCappedCylY(q, 0.160, 0.275, 0.285) - 0.015;
    d = tmSmin(d, tmSdEllipsoid(q, vec3(0.0, 0.640, 0.0), vec3(0.460, 0.350, 0.460)), 0.15);
    d = tmSmin(d, tmSdEllipsoid(q, vec3(0.0, 0.950, 0.0), vec3(0.280, 0.210, 0.280)), 0.12);
    d = tmSmin(d, tmSdCappedCylY(q, 1.040, 1.235, 0.105) - 0.012, 0.07);
    d = tmSmin(d, tmSdEllipsoid(q, vec3(0.0, 1.245, 0.0), vec3(0.190, 0.055, 0.190)), 0.035);
    float cavity = tmSdCappedCylY(q, 1.185, 1.450, 0.082);
    d = tmSmax(d, -cavity, 0.012);
    return d * scale;
}

bool tmBoundingSphere(vec3 ro, vec3 rd, vec3 c, float r, out float t0, out float t1) {
    vec3 oc = ro - c;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - r * r;
    float disc = b * b - cc;
    if (disc < 0.0) {
        t0 = 0.0;
        t1 = 0.0;
        return false;
    }
    float s = sqrt(disc);
    t0 = -b - s;
    t1 = -b + s;
    return t1 > 0.0;
}

bool tmIntersectVase(vec3 ro, vec3 rd, out float tOut, out vec3 nOut) {
    float t0;
    float t1;
    tOut = 0.0;
    nOut = vec3(0.0, 1.0, 0.0);
    if (!tmBoundingSphere(ro, rd, vec3(0.0, 0.8155, 0.0), 0.95, t0, t1)) {
        return false;
    }
    float t = max(t0, 0.05);
    float tEnd = min(t1, 12.0);
    for (int i = 0; i < 96; ++i) {
        vec3 p = ro + rd * t;
        float d = tmVaseSdf(p);
        if (d < 0.0008) {
            vec2 e = vec2(0.0015, -0.0015);
            nOut = normalize(e.xyy * tmVaseSdf(p + e.xyy) +
                             e.yyx * tmVaseSdf(p + e.yyx) +
                             e.yxy * tmVaseSdf(p + e.yxy) +
                             e.xxx * tmVaseSdf(p + e.xxx));
            tOut = t;
            return true;
        }
        t += max(d * 0.85, 0.0005);
        if (t > tEnd) {
            break;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Scene 3: complex octagonal moka pot (CylindricalMapping)
// ---------------------------------------------------------------------------

void tmClipPlane(vec3 n, float d, vec3 ro, vec3 rd,
                 inout float tE, inout float tX, inout vec3 nE, inout vec3 nX, inout bool valid) {
    float denom = dot(n, rd);
    float num = d - dot(n, ro);
    if (abs(denom) < 1.0e-7) {
        if (num < 0.0) {
            valid = false;
        }
        return;
    }
    float t = num / denom;
    if (denom < 0.0) {
        if (t > tE) {
            tE = t;
            nE = n;
        }
    } else {
        if (t < tX) {
            tX = t;
            nX = n;
        }
    }
}

bool tmConvexHit(float tE, float tX, vec3 nE, vec3 nX, bool valid,
                 out float tOut, out vec3 nOut) {
    tOut = 0.0;
    nOut = vec3(0.0, 1.0, 0.0);
    if (!valid || tE > tX || tX <= 1.0e-4) {
        return false;
    }
    if (tE > 1.0e-4) {
        tOut = tE;
        nOut = nE;
        return true;
    }
    tOut = tX;
    nOut = nX;
    return true;
}

// Eight horizontal normal directions of a regular octagon at 45 degree steps
// (flat facet faces +Z). Precomputed to avoid sin/cos inside the ray loop.
const vec2 TM_OCT_DIR[8] = vec2[8](
    vec2(0.0, 1.0),
    vec2(0.70710678, 0.70710678),
    vec2(1.0, 0.0),
    vec2(0.70710678, -0.70710678),
    vec2(0.0, -1.0),
    vec2(-0.70710678, -0.70710678),
    vec2(-1.0, 0.0),
    vec2(-0.70710678, 0.70710678));

// Regular octagonal frustum around Y with apothems a0 (at y0) and a1 (at y1).
// A flat facet faces +Z; the eight outward side normals are at 45 degree steps.
bool tmIntersectOctFrustum(vec3 ro, vec3 rd, vec4 prm, out float tOut, out vec3 nOut) {
    float y0 = prm.x;
    float y1 = prm.y;
    float a0 = prm.z;
    float a1 = prm.w;
    float invH = 1.0 / max(y1 - y0, 1.0e-5);
    float s = (a1 - a0) * invH;
    float invL = inversesqrt(1.0 + s * s);

    float tE = -1.0e20;
    float tX = 1.0e20;
    vec3 nE = vec3(0.0);
    vec3 nX = vec3(0.0);
    bool valid = true;

    for (int k = 0; k < 8; ++k) {
        vec2 nh = TM_OCT_DIR[k];
        vec3 n = vec3(nh.x * invL, -s * invL, nh.y * invL);
        float d = (a0 - s * y0) * invL;
        tmClipPlane(n, d, ro, rd, tE, tX, nE, nX, valid);
    }
    tmClipPlane(vec3(0.0, 1.0, 0.0), y1, ro, rd, tE, tX, nE, nX, valid);
    tmClipPlane(vec3(0.0, -1.0, 0.0), -y0, ro, rd, tE, tX, nE, nX, valid);
    return tmConvexHit(tE, tX, nE, nX, valid, tOut, nOut);
}

void tmSlabAxis(float o, float d, float h, int axis,
                inout float tE, inout float tX, inout vec3 nE, inout vec3 nX, inout bool valid) {
    if (abs(d) < 1.0e-7) {
        if (abs(o) > h) {
            valid = false;
        }
        return;
    }
    float inv = 1.0 / d;
    float t1 = (-h - o) * inv;
    float t2 = (h - o) * inv;
    vec3 n1;
    vec3 n2;
    if (axis == 0) {
        n1 = vec3(-1.0, 0.0, 0.0);
        n2 = vec3(1.0, 0.0, 0.0);
    } else if (axis == 1) {
        n1 = vec3(0.0, -1.0, 0.0);
        n2 = vec3(0.0, 1.0, 0.0);
    } else {
        n1 = vec3(0.0, 0.0, -1.0);
        n2 = vec3(0.0, 0.0, 1.0);
    }
    if (t1 > t2) {
        float tf = t1;
        t1 = t2;
        t2 = tf;
        vec3 nf = n1;
        n1 = n2;
        n2 = nf;
    }
    if (t1 > tE) {
        tE = t1;
        nE = n1;
    }
    if (t2 < tX) {
        tX = t2;
        nX = n2;
    }
}

// Oriented box rotated around Z (handle segments).
void tmObbTest(vec3 ro, vec3 rd, vec2 c, float ang, vec2 halfXY, float hz,
               inout float bestT, inout vec3 bestN, inout int bestMat, int mat) {
    float cs = cos(ang);
    float sn = sin(ang);
    vec2 rel = ro.xy - c;
    vec3 o = vec3(cs * rel.x + sn * rel.y, -sn * rel.x + cs * rel.y, ro.z);
    vec3 d = vec3(cs * rd.x + sn * rd.y, -sn * rd.x + cs * rd.y, rd.z);

    float tE = -1.0e20;
    float tX = 1.0e20;
    vec3 nE = vec3(0.0);
    vec3 nX = vec3(0.0);
    bool valid = true;
    tmSlabAxis(o.x, d.x, halfXY.x, 0, tE, tX, nE, nX, valid);
    tmSlabAxis(o.y, d.y, halfXY.y, 1, tE, tX, nE, nX, valid);
    tmSlabAxis(o.z, d.z, hz, 2, tE, tX, nE, nX, valid);

    float t;
    vec3 nl;
    if (!tmConvexHit(tE, tX, nE, nX, valid, t, nl)) {
        return;
    }
    if (t > 1.0e-4 && t < bestT) {
        bestT = t;
        bestMat = mat;
        bestN = vec3(cs * nl.x - sn * nl.y, sn * nl.x + cs * nl.y, nl.z);
    }
}

// Z-aligned capped cylinder (brass safety valve on the front facet).
bool tmIntersectCylinderZ(vec3 ro, vec3 rd, vec2 c, float radius, float z0, float z1,
                          out float tOut, out vec3 nOut) {
    float best = 1.0e20;
    vec3 bn = vec3(0.0, 0.0, 1.0);

    vec2 oc = ro.xy - c;
    vec2 d = rd.xy;
    float a = dot(d, d);
    if (a > 1.0e-9) {
        float b = dot(oc, d);
        float cc = dot(oc, oc) - radius * radius;
        float disc = b * b - a * cc;
        if (disc > 0.0) {
            float s = sqrt(disc);
            float t = (-b - s) / a;
            if (t > 1.0e-4) {
                float z = ro.z + rd.z * t;
                if (z >= z0 && z <= z1) {
                    best = t;
                    bn = normalize(vec3(oc + d * t, 0.0));
                }
            }
            float t2 = (-b + s) / a;
            if (t2 > 1.0e-4 && t2 < best) {
                float z = ro.z + rd.z * t2;
                if (z >= z0 && z <= z1) {
                    best = t2;
                    bn = normalize(vec3(oc + d * t2, 0.0));
                }
            }
        }
    }
    if (abs(rd.z) > 1.0e-7) {
        float tFront = (z1 - ro.z) / rd.z;
        if (tFront > 1.0e-4 && tFront < best) {
            vec2 q = ro.xy + rd.xy * tFront - c;
            if (dot(q, q) <= radius * radius) {
                best = tFront;
                bn = vec3(0.0, 0.0, rd.z < 0.0 ? 1.0 : -1.0);
            }
        }
        float tBack = (z0 - ro.z) / rd.z;
        if (tBack > 1.0e-4 && tBack < best) {
            vec2 q = ro.xy + rd.xy * tBack - c;
            if (dot(q, q) <= radius * radius) {
                best = tBack;
                bn = vec3(0.0, 0.0, rd.z < 0.0 ? -1.0 : 1.0);
            }
        }
    }

    if (best > 1.0e19) {
        return false;
    }
    tOut = best;
    nOut = bn;
    return true;
}

void tmMokaFrustumTest(vec3 ro, vec3 rd, vec4 prm, int mat,
                       inout float bestT, inout vec3 bestN, inout int bestMat) {
    float t;
    vec3 n;
    if (tmIntersectOctFrustum(ro, rd, prm, t, n) && t > 1.0e-4 && t < bestT) {
        bestT = t;
        bestN = n;
        bestMat = mat;
    }
}

bool tmIntersectMoka(vec3 ro, vec3 rd, out float tOut, out vec3 nOut, out int matOut) {
    // Bounding sphere skips the full primitive stack for most background pixels.
    float bs0;
    float bs1;
    if (!tmBoundingSphere(ro, rd, vec3(0.0, 0.725, 0.0), 0.75, bs0, bs1)) {
        return false;
    }

    float bestT = 1.0e20;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestMat = TM_MAT_NONE;

    // Octagonal body stack.
    tmMokaFrustumTest(ro, rd, TM_FR_BOILER, TM_MAT_STEEL, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_BAND, TM_MAT_DARK, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_UPPER, TM_MAT_STEEL, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_RIM, TM_MAT_STEEL, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_LID, TM_MAT_STEEL, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_KNOB_BASE, TM_MAT_PLASTIC, bestT, bestN, bestMat);
    tmMokaFrustumTest(ro, rd, TM_FR_KNOB, TM_MAT_PLASTIC, bestT, bestN, bestMat);

    // Black angular handle: upper arm, outer grip, lower arm.
    tmObbTest(ro, rd, vec2(-0.415, 0.945), -0.10, vec2(0.145, 0.055), 0.072,
              bestT, bestN, bestMat, TM_MAT_PLASTIC);
    tmObbTest(ro, rd, vec2(-0.560, 0.735), -0.06, vec2(0.050, 0.240), 0.072,
              bestT, bestN, bestMat, TM_MAT_PLASTIC);
    tmObbTest(ro, rd, vec2(-0.425, 0.492), 0.10, vec2(0.140, 0.055), 0.072,
              bestT, bestN, bestMat, TM_MAT_PLASTIC);

    // Triangular prism spout on the upper right rim.
    {
        float tE = -1.0e20;
        float tX = 1.0e20;
        vec3 nE = vec3(0.0);
        vec3 nX = vec3(0.0);
        bool valid = true;
        tmClipPlane(vec3(-1.0, 0.0, 0.0), -0.285, ro, rd, tE, tX, nE, nX, valid);
        tmClipPlane(normalize(vec3(0.0947, 0.9955, 0.0)), 1.0872, ro, rd, tE, tX, nE, nX, valid);
        tmClipPlane(normalize(vec3(0.2315, -0.9728, 0.0)), -0.9019, ro, rd, tE, tX, nE, nX, valid);
        tmClipPlane(vec3(0.0, 0.0, 1.0), 0.085, ro, rd, tE, tX, nE, nX, valid);
        tmClipPlane(vec3(0.0, 0.0, -1.0), 0.085, ro, rd, tE, tX, nE, nX, valid);
        float t;
        vec3 n;
        if (tmConvexHit(tE, tX, nE, nX, valid, t, n) && t > 1.0e-4 && t < bestT) {
            bestT = t;
            bestN = n;
            bestMat = TM_MAT_STEEL;
        }
    }

    // Brass safety valve on the front facet of the boiler.
    {
        float t;
        vec3 n;
        if (tmIntersectCylinderZ(ro, rd, vec2(-0.10, 0.41), 0.034, 0.310, 0.365, t, n) &&
            t > 1.0e-4 && t < bestT) {
            bestT = t;
            bestN = n;
            bestMat = TM_MAT_BRASS;
        }
    }

    if (bestMat == TM_MAT_NONE) {
        return false;
    }
    tOut = bestT;
    nOut = bestN;
    matOut = bestMat;
    return true;
}

// ---------------------------------------------------------------------------
// Scene trace + mapping lookup + shading
// ---------------------------------------------------------------------------

void tmTraceScene(vec3 ro, vec3 rd, int mode, out TmHit hit) {
    hit.t = 1.0e20;
    hit.p = vec3(0.0);
    hit.n = vec3(0.0, 1.0, 0.0);
    hit.kind = TM_KIND_NONE;
    hit.mat = TM_MAT_NONE;
    hit.face = 0;
    hit.sub = 0;
    hit.localP = vec3(0.0);

    if (rd.y < -1.0e-6) {
        float t = -ro.y / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t;
            hit.kind = TM_KIND_FLOOR;
            hit.p = ro + rd * t;
            hit.n = vec3(0.0, 1.0, 0.0);
        }
    }
    {
        float t;
        vec3 n;
        int sub;
        if (tmIntersectCylinder(ro, rd, TM_PEDESTAL_RADIUS, 0.0, TM_PEDESTAL_HEIGHT, t, n, sub) &&
            t > 1.0e-4 && t < hit.t) {
            hit.t = t;
            hit.kind = TM_KIND_PEDESTAL;
            hit.sub = sub;
            hit.p = ro + rd * t;
            hit.n = n;
        }
    }

    if (mode == 0) {
        float t;
        vec3 n;
        vec3 lp;
        int face;
        if (tmIntersectCube(ro, rd, t, n, lp, face) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.kind = TM_KIND_OBJECT;
            hit.mat = TM_MAT_TILE;
            hit.face = face;
            hit.localP = lp;
        }
    } else if (mode == 1) {
        float t;
        vec3 n;
        if (tmIntersectVase(ro, rd, t, n) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.kind = TM_KIND_OBJECT;
            hit.mat = TM_MAT_PORCELAIN;
        }
    } else if (mode == 2) {
        float t;
        vec3 n;
        if (tmIntersectSphere(ro, rd, TM_SPHERE_CENTER, TM_SPHERE_RADIUS, t, n) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.kind = TM_KIND_OBJECT;
            hit.mat = TM_MAT_WOOD;
        }
    } else {
        float t;
        vec3 n;
        int mat;
        if (tmIntersectMoka(ro, rd, t, n, mat) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.kind = TM_KIND_OBJECT;
            hit.mat = mat;
        }
    }
}

vec2 tmSceneUv(TmHit hit, vec3 p) {
    if (hit.mat == TM_MAT_TILE) {
        vec3 lp = tmRotateY(p - TM_CUBE_CENTER, -TM_CUBE_YAW);
        return tmCubeUv(lp, hit.face);
    }
    if (hit.mat == TM_MAT_PORCELAIN) {
        return vec2(0.5 + p.x / (2.0 * TM_PLANAR_SCALE),
                    0.5 - (p.y - TM_PLANAR_CY) / (2.0 * TM_PLANAR_SCALE));
    }
    if (hit.mat == TM_MAT_WOOD) {
        vec3 q = normalize(p - TM_SPHERE_CENTER);
        float theta = acos(clamp(q.y, -1.0, 1.0));
        float phi = atan(q.x, q.z);
        return vec2(fract(phi / TM_TWO_PI + 0.5), theta / TM_PI);
    }
    // TM_MAT_STEEL: cylindrical mapping around the vertical moka pot axis.
    float phi = atan(p.x, p.z);
    float u = fract(phi / TM_TWO_PI + 0.5);
    float v = clamp((TM_MOKA_UV_TOP - p.y) / (TM_MOKA_UV_TOP - TM_MOKA_UV_BOTTOM), 0.0, 1.0);
    return vec2(u, v);
}

vec3 tmRayDir(vec2 uv) {
    vec4 world = scene.inverseViewProj * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(world.xyz / world.w - scene.cameraPosition.xyz);
}

// Intersect a neighboring pixel ray with the tangent plane at the primary hit
// (first-order PBRT surface differential). Returns false if the plane is
// nearly parallel or the intersection lies behind the camera.
bool tmNeighborPoint(vec3 ro, vec3 dirN, TmHit hit, out vec3 pOut) {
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
    if (len > 0.35) {
        dp *= 0.35 / len;
    }
    pOut = hit.p + dp;
    return true;
}

vec3 tmShadeRay(vec2 suv, int mode, vec2 screenDx, vec2 screenDy) {
    vec3 ro = scene.cameraPosition.xyz;
    vec2 cuv = clamp(suv, vec2(0.0), vec2(1.0));
    vec3 rd = tmRayDir(cuv);

    TmHit hit;
    tmTraceScene(ro, rd, mode, hit);

    if (hit.kind == TM_KIND_NONE) {
        return tmBackground(rd);
    }
    if (hit.kind == TM_KIND_FLOOR) {
        return tmShadeFloor(hit.p, tmBackground(rd));
    }
    if (hit.kind == TM_KIND_PEDESTAL) {
        return tmShadePedestal(hit.p, hit.n, hit.sub);
    }

    vec3 V = normalize(ro - hit.p);
    float ao = mix(0.70, 1.0, smoothstep(0.16, 0.42, hit.p.y));

    if (hit.mat == TM_MAT_TILE || hit.mat == TM_MAT_WOOD ||
        hit.mat == TM_MAT_PORCELAIN || hit.mat == TM_MAT_STEEL) {
        vec2 uv = tmSceneUv(hit, hit.p);
        vec2 duvx = vec2(0.06, 0.0);
        vec2 duvy = vec2(0.0, 0.06);
        vec3 pnx;
        vec3 pny;
        vec3 rdX = tmRayDir(clamp(cuv + screenDx, vec2(0.0), vec2(1.0)));
        vec3 rdY = tmRayDir(clamp(cuv + screenDy, vec2(0.0), vec2(1.0)));
        if (tmNeighborPoint(ro, rdX, hit, pnx)) {
            duvx = tmSceneUv(hit, pnx) - uv;
        }
        if (tmNeighborPoint(ro, rdY, hit, pny)) {
            duvy = tmSceneUv(hit, pny) - uv;
        }

        if (hit.mat == TM_MAT_STEEL) {
            vec3 tex = textureGrad(uTexture, tmRectUv(TM_RECT_METAL, uv),
                                   tmRectDiff(TM_RECT_METAL, duvx),
                                   tmRectDiff(TM_RECT_METAL, duvy)).rgb;
            float lum = dot(tex, vec3(0.3333));
            float rough = mix(0.16, 0.32, clamp(1.0 - lum * 1.35, 0.0, 1.0));
            return tmShadePbr(tex, 1.0, rough, 1.0, 0.04, hit.n, V, ao);
        }
        if (hit.mat == TM_MAT_WOOD) {
            vec3 tex = textureGrad(uTexture, tmRectUv(TM_RECT_WOOD, uv),
                                   tmRectDiff(TM_RECT_WOOD, duvx),
                                   tmRectDiff(TM_RECT_WOOD, duvy)).rgb;
            return tmShadePbr(tex, 0.0, 0.46, 0.22, 0.035, hit.n, V, ao);
        }
        if (hit.mat == TM_MAT_PORCELAIN) {
            vec3 tex = textureGrad(uTexture, tmRectUv(TM_RECT_PORCELAIN, uv),
                                   tmRectDiff(TM_RECT_PORCELAIN, duvx),
                                   tmRectDiff(TM_RECT_PORCELAIN, duvy)).rgb;
            vec3 shaded = tmShadePbr(tex, 0.0, 0.10, 0.85, 0.05, hit.n, V, ao);
            // Darken the hollow mouth interior of the vase.
            float rr = length(hit.p.xz);
            float cavity = smoothstep(1.30, 1.33, hit.p.y) * (1.0 - smoothstep(0.10, 0.14, rr));
            return shaded * mix(1.0, 0.16, cavity);
        }

        // TM_MAT_TILE: each cube face samples its own art-deco tile.
        int tile = tmCubeTile(hit.face);
        vec4 rect = tmTileRect(tile);
        vec3 tex = textureGrad(uTexture, tmRectUv(rect, uv),
                               tmRectDiff(rect, duvx), tmRectDiff(rect, duvy)).rgb;
        return tmShadePbr(tex, 0.0, 0.30, 0.55, 0.04, hit.n, V, ao);
    }

    if (hit.mat == TM_MAT_DARK) {
        return tmShadePbr(vec3(0.030, 0.033, 0.038), 0.85, 0.32, 0.80, 0.04, hit.n, V, ao);
    }
    if (hit.mat == TM_MAT_PLASTIC) {
        return tmShadePbr(vec3(0.0035, 0.0038, 0.0042), 0.0, 0.28, 0.35, 0.05, hit.n, V, ao);
    }
    if (hit.mat == TM_MAT_BRASS) {
        vec3 brass = vec3(0.600, 0.350, 0.075);
        if (hit.n.z > 0.8) {
            float rv = length(hit.p.xy - vec2(-0.10, 0.41));
            brass = mix(vec3(0.78, 0.55, 0.18), vec3(0.44, 0.23, 0.05),
                        smoothstep(0.014, 0.032, rv));
        }
        return tmShadePbr(brass, 1.0, 0.20, 0.95, 0.04, hit.n, V, ao);
    }
    return tmBackground(rd);
}

vec3 texmappingShadeScene() {
    int mode = int(clamp(pc.specular + 0.5, 0.0, 3.0));
    vec2 uv = clamp(vUV, vec2(0.0), vec2(1.0));
    // Evaluated unconditionally so screen derivatives are always well defined.
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);

    // 2x2 rotated-grid supersampling for clean ray-traced silhouettes.
    vec2 offs[4] = vec2[4](
        vec2(-0.375, -0.125),
        vec2(0.125, -0.375),
        vec2(0.375, 0.125),
        vec2(-0.125, 0.375));
    vec3 acc = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec2 suv = clamp(uv + dx * offs[i].x + dy * offs[i].y, vec2(0.0), vec2(1.0));
        acc += tmShadeRay(suv, mode, dx, dy);
    }
    return acc * 0.25;
}
