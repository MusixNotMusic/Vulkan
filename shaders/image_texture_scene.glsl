// PBRT Chapter 10.4 — Image Texture (included by scene.frag;
// MATERIAL_PBR_IMAGETEX_SCENE branch).
//
// A 1024x1024 CPU-generated ornamental tile image (dynamic RGBA8 with the
// engine's full 11-level mip chain) is evaluated with the PBRT 10.4 image
// texture pipeline:
//   * texture mapping gives (s,t) and differentials dstdx / dstdy
//   * t is flipped for image lookup (image row 0 is the top row)
//   * MIPMap filtering:
//       - Point      : PBRT width -> level, nearest texel
//       - Bilinear   : PBRT width -> level, triangle 2x2 bilerp on that level
//       - Trilinear  : bilerp on floor(level) and floor(level)+1, blended
//       - EWA        : elliptical Gaussian filter from the two differential
//                      vectors, shorter axis picks the level, max anisotropy 8,
//                      analytic weight exp(-2 r^2) - exp(-2) (PBRT LUT formula)
//   * scale multiply, ClampZero, optional invert (1 - rgb)
// Wrap modes follow PBRT 4: Repeat, Clamp, Black (out-of-bounds texels are 0).
//
// Scene: a dark studio with a receding ornamental-tile floor (strongly
// foreshortened, repeated image texture), a glossy orb wrapped with spherical
// image mapping, and a framed planar panel showing the full image at
// magnification. UV derivatives come from neighboring pixel rays intersected
// with the local tangent plane at the hit (PBRT surface differentials).
//
// PBRT Chapter 10.5.4 bump mapping is layered on the floor tiles: the texture
// alpha channel stores a height field aligned with the tile artwork (grout
// grooves, bevels, raised star/medallion/checker relief), sampled as a
// FloatTexture and differentiated with PBRT's forward-difference BumpMap():
//   dpdu' = dpdu + (d(u+du,v) - d(u,v))/du * n
//   dpdv' = dpdv + (d(u,v+dv) - d(u,v))/dv * n
//   n'    = normalize(cross(dpdv', dpdu'))
// with du = 0.5(|ds/dx|+|ds/dy|), dv = 0.5(|dt/dx|+|dt/dy|) (PBRT offsets).
//
// Push-constant field mapping:
//   textureId    = 1024x1024 RGBA8 ornamental tile image + height in alpha (11 mips)
//   pc.specular  = view: 0 = 2x2 comparison grid, 1 Point, 2 Bilinear,
//                  3 Trilinear, 4 EWA, 5 Footprint Debug
//   pc.roughness = wrap: 0 Repeat, 1 Clamp, 2 Black
//   pc.metallic  = image texture scale (float)
//   pc.emissive  = invert flag (> 0.5)
//   pc.transmission = floor bump mapping flag (> 0.5 = enabled)

const float IT_PI = 3.14159265359;
const float IT_TWO_PI = 6.28318530718;
const int IT_IMAGE_SIZE = 1024;
const int IT_MIP_LEVELS = 11;
const float IT_MAX_ANISO = 8.0;

const int IT_FILTER_POINT = 0;
const int IT_FILTER_BILINEAR = 1;
const int IT_FILTER_TRILINEAR = 2;
const int IT_FILTER_EWA = 3;

const int IT_WRAP_REPEAT = 0;
const int IT_WRAP_CLAMP = 1;
const int IT_WRAP_BLACK = 2;

const int IT_VIEW_GRID = 0;
const int IT_VIEW_DEBUG = 5;

const int IT_KIND_NONE = 0;
const int IT_KIND_FLOOR = 1;
const int IT_KIND_PEDESTAL = 2;
const int IT_KIND_SPHERE = 3;
const int IT_KIND_PANEL_IMAGE = 4;
const int IT_KIND_PANEL_FRAME = 5;

const vec3 IT_SPHERE_CENTER = vec3(-0.70, 0.74, 0.08);
const float IT_SPHERE_RADIUS = 0.58;
const vec2 IT_PEDESTAL_CENTER_XZ = vec2(-0.70, 0.08);
const float IT_PEDESTAL_RADIUS = 0.72;
const float IT_PEDESTAL_HEIGHT = 0.16;

const vec3 IT_PANEL_CENTER = vec3(0.68, 0.66, -0.28);
const vec2 IT_PANEL_HALF = vec2(0.66, 0.66);
const float IT_PANEL_HALF_DEPTH = 0.035;
const float IT_PANEL_YAW = -0.20;
const float IT_PANEL_BORDER = 0.055;
const float IT_FLOOR_TILE_SCALE = 0.70;
const float IT_BUMP_SCALE = 0.075;

// Raking key light: low enough to make the bump-mapped tile bevels and grout
// grooves produce strong directional light/shadow contrast on the floor.
const vec3 IT_LIGHT_DIR = normalize(vec3(-0.60, 0.58, 0.52));
const vec3 IT_KEY_LIGHT = vec3(1.000, 0.950, 0.860) * 3.15;

struct ItHit {
    float t;
    vec3 p;
    vec3 n;
    int kind;
    vec3 localP;
};

// ---------------------------------------------------------------------------
// PBRT 10.4 image texture evaluation (MIP map access + filters + wrap modes)
// ---------------------------------------------------------------------------

int itMipRes(int level) {
    return max(1, IT_IMAGE_SIZE >> level);
}

// Fetch one RGBA texel at a mip level with PBRT wrap handling.
// Coordinates are in image space: row 0 is the top image row.
// RGB holds the ornamental tile colour, A holds the height field used by bump
// mapping (both channels share the same GPU mip chain).
vec4 itTexel(int x, int y, int level, int wrapMode) {
    int res = itMipRes(level);
    if (wrapMode == IT_WRAP_BLACK) {
        if (x < 0 || y < 0 || x >= res || y >= res) {
            return vec4(0.0);
        }
    } else if (wrapMode == IT_WRAP_REPEAT) {
        int mask = res - 1;  // mip resolutions are powers of two
        x = x & mask;
        y = y & mask;
    } else {
        x = clamp(x, 0, res - 1);
        y = clamp(y, 0, res - 1);
    }
    return texelFetch(uTexture, ivec2(x, y), level);
}

int itRoundAway(float v) {
    return (v >= 0.0) ? int(floor(v + 0.5)) : int(ceil(v - 0.5));
}

// PBRT Image::BilerpChannel — triangle filter over 4 texels on one mip level.
vec4 itBilerp(int level, vec2 st, int wrapMode) {
    float res = float(itMipRes(level));
    float x = st.x * res - 0.5;
    float y = st.y * res - 0.5;
    int xi = int(floor(x));
    int yi = int(floor(y));
    float dx = x - float(xi);
    float dy = y - float(yi);
    vec4 v00 = itTexel(xi, yi, level, wrapMode);
    vec4 v10 = itTexel(xi + 1, yi, level, wrapMode);
    vec4 v01 = itTexel(xi, yi + 1, level, wrapMode);
    vec4 v11 = itTexel(xi + 1, yi + 1, level, wrapMode);
    return mix(mix(v00, v10, dx), mix(v01, v11, dx), dy);
}

// PBRT MIPMap::EWA — Gaussian-weighted sum over texels inside the ellipse.
vec4 itEwa(int level, vec2 st, vec2 dst0, vec2 dst1, int wrapMode) {
    if (level >= IT_MIP_LEVELS) {
        return itTexel(0, 0, IT_MIP_LEVELS - 1, wrapMode);
    }
    float res = float(itMipRes(level));
    vec2 ps = st * res - 0.5;
    vec2 d0 = dst0 * res;
    vec2 d1 = dst1 * res;

    // Implicit ellipse coefficients (PBRT 10.4.3).
    float A = d0.y * d0.y + d1.y * d1.y + 1.0;
    float B = -2.0 * (d0.x * d0.y + d1.x * d1.y);
    float C = d0.x * d0.x + d1.x * d1.x + 1.0;
    float invF = 1.0 / max(A * C - 0.25 * B * B, 1.0e-12);
    A *= invF;
    B *= invF;
    C *= invF;

    float det = max(-B * B + 4.0 * A * C, 1.0e-12);
    float invDet = 1.0 / det;
    float uSqrt = sqrt(max(det * C, 0.0));
    float vSqrt = sqrt(max(A * det, 0.0));
    int s0 = int(ceil(ps.x - 2.0 * invDet * uSqrt));
    int s1 = int(floor(ps.x + 2.0 * invDet * uSqrt));
    int t0 = int(ceil(ps.y - 2.0 * invDet * vSqrt));
    int t1 = int(floor(ps.y + 2.0 * invDet * vSqrt));

    vec4 sum = vec4(0.0);
    float sumWts = 0.0;
    for (int ty = t0; ty <= t1; ++ty) {
        float tt = float(ty) - ps.y;
        for (int tx = s0; tx <= s1; ++tx) {
            float ss = float(tx) - ps.x;
            float r2 = A * ss * ss + B * ss * tt + C * tt * tt;
            if (r2 < 1.0) {
                // MIPFilterLUT analytic formula: exp(-2 r^2) - exp(-2).
                float w = exp(-2.0 * r2) - 0.135335283;
                sum += w * itTexel(tx, ty, level, wrapMode);
                sumWts += w;
            }
        }
    }
    return sum / max(sumWts, 1.0e-6);
}

// PBRT MIPMap::Filter — st is in image space (row 0 top); dst0/dst1 are
// screen-space derivatives of st. Returns RGBA (RGB colour, A bump height).
vec4 itFilterImage(vec2 st, vec2 dst0, vec2 dst1, int filterMode, int wrapMode) {
    if (filterMode != IT_FILTER_EWA) {
        float width = 2.0 * max(max(abs(dst0.x), abs(dst0.y)),
                                max(abs(dst1.x), abs(dst1.y)));
        float level = float(IT_MIP_LEVELS - 1) + log2(max(width, 1.0e-8));
        if (level >= float(IT_MIP_LEVELS - 1)) {
            return itTexel(0, 0, IT_MIP_LEVELS - 1, wrapMode);
        }
        int iLevel = max(0, int(floor(level)));

        if (filterMode == IT_FILTER_POINT) {
            int res = itMipRes(iLevel);
            ivec2 p = ivec2(itRoundAway(st.x * float(res) - 0.5),
                           itRoundAway(st.y * float(res) - 0.5));
            return itTexel(p.x, p.y, iLevel, wrapMode);
        }
        if (filterMode == IT_FILTER_BILINEAR) {
            return itBilerp(iLevel, st, wrapMode);
        }
        // Trilinear.
        if (iLevel == 0) {
            return itBilerp(0, st, wrapMode);
        }
        vec4 c0 = itBilerp(iLevel, st, wrapMode);
        vec4 c1 = itBilerp(iLevel + 1, st, wrapMode);
        return mix(c0, c1, clamp(level - float(iLevel), 0.0, 1.0));
    }

    // EWA anisotropic filtering.
    vec2 d0 = dst0;
    vec2 d1 = dst1;
    if (dot(d0, d0) < dot(d1, d1)) {
        vec2 tmp = d0;
        d0 = d1;
        d1 = tmp;
    }
    float longer = length(d0);
    float shorter = length(d1);
    if (shorter * IT_MAX_ANISO < longer && shorter > 0.0) {
        float scale = longer / (shorter * IT_MAX_ANISO);
        d1 *= scale;
        shorter *= scale;
    }
    if (shorter == 0.0) {
        return itBilerp(0, st, wrapMode);
    }

    float lod = max(0.0, float(IT_MIP_LEVELS - 1) + log2(shorter));
    int ilod = int(floor(lod));
    vec4 c0 = itEwa(ilod, st, d0, d1, wrapMode);
    vec4 c1 = itEwa(ilod + 1, st, d0, d1, wrapMode);
    return mix(c0, c1, clamp(lod - float(ilod), 0.0, 1.0));
}

// ImageTextureBase::Evaluate: map st (t up) -> image coordinates via t flip,
// filter with differentials, multiply by scale, ClampZero, optional invert.
vec3 itImageTexture(vec2 uvUp, vec2 dUvDx, vec2 dUvDy,
                    int filterMode, int wrapMode, float scale, bool invert) {
    vec2 st = vec2(uvUp.x, 1.0 - uvUp.y);
    vec2 dst0 = vec2(dUvDx.x, -dUvDx.y);
    vec2 dst1 = vec2(dUvDy.x, -dUvDy.y);
    vec3 rgb = itFilterImage(st, dst0, dst1, filterMode, wrapMode).rgb * scale;
    rgb = max(rgb, vec3(0.0));
    if (invert) {
        rgb = max(vec3(1.0) - rgb, vec3(0.0));
    }
    return rgb;
}

// ---------------------------------------------------------------------------
// Bump mapping height channel (PBRT 10.5.4)
// The alpha channel of the same texture stores a height field aligned with the
// tile artwork. It is sampled as a FloatTexture (trilinear MIP filtering, same
// wrap mode) and differentiated with the PBRT forward-difference bump formula.
// ---------------------------------------------------------------------------

float itFilterHeight(vec2 st, vec2 dst0, vec2 dst1, int wrapMode) {
    float width = 2.0 * max(max(abs(dst0.x), abs(dst0.y)),
                            max(abs(dst1.x), abs(dst1.y)));
    float level = float(IT_MIP_LEVELS - 1) + log2(max(width, 1.0e-8));
    if (level >= float(IT_MIP_LEVELS - 1)) {
        return itTexel(0, 0, IT_MIP_LEVELS - 1, wrapMode).a;
    }
    int iLevel = max(0, int(floor(level)));
    if (iLevel == 0) {
        return itBilerp(0, st, wrapMode).a;
    }
    vec4 c0 = itBilerp(iLevel, st, wrapMode);
    vec4 c1 = itBilerp(iLevel + 1, st, wrapMode);
    return mix(c0.a, c1.a, clamp(level - float(iLevel), 0.0, 1.0));
}

// Height at mapping coordinate uvUp (t up), independent of colour filter/wrap.
float itHeightAt(vec2 uvUp, vec2 dUvDx, vec2 dUvDy, int wrapMode) {
    vec2 st = vec2(uvUp.x, 1.0 - uvUp.y);
    vec2 dst0 = vec2(dUvDx.x, -dUvDx.y);
    vec2 dst1 = vec2(dUvDy.x, -dUvDy.y);
    return itFilterHeight(st, dst0, dst1, wrapMode);
}

// Debug heat-map used by view 5: EWA mip level 0..6+ (blue -> cyan -> green
// -> yellow -> red) with anisotropy whitening.
vec3 itHeatColor(float lod) {
    float t = clamp(lod / 6.0, 0.0, 1.0);
    vec3 blue = vec3(0.020, 0.050, 0.650);
    vec3 cyan = vec3(0.000, 0.450, 0.750);
    vec3 green = vec3(0.020, 0.550, 0.080);
    vec3 yellow = vec3(0.850, 0.550, 0.020);
    vec3 red = vec3(0.850, 0.030, 0.010);
    if (t < 0.25) {
        return mix(blue, cyan, smoothstep(0.0, 0.25, t));
    }
    if (t < 0.5) {
        return mix(cyan, green, smoothstep(0.25, 0.5, t));
    }
    if (t < 0.75) {
        return mix(green, yellow, smoothstep(0.5, 0.75, t));
    }
    return mix(yellow, red, smoothstep(0.75, 1.0, t));
}

vec3 itFootprintDebug(vec2 dUvDx, vec2 dUvDy) {
    // Same EWA axis handling as MIPMap::Filter, LOD in PBRT units
    // (IT_MIP_LEVELS - 1 + log2(shorter)).
    vec2 d0 = dUvDx;
    vec2 d1 = dUvDy;
    if (dot(d0, d0) < dot(d1, d1)) {
        vec2 tmp = d0;
        d0 = d1;
        d1 = tmp;
    }
    float longer = length(d0);
    float shorter = length(d1);
    float aniso = (shorter > 1.0e-8) ? clamp(longer / shorter, 1.0, IT_MAX_ANISO) : IT_MAX_ANISO;
    if (shorter * IT_MAX_ANISO < longer && shorter > 0.0) {
        shorter = longer / IT_MAX_ANISO;
    }
    float lod = max(0.0, float(IT_MIP_LEVELS - 1) + log2(max(shorter, 1.0e-8)));
    vec3 heat = itHeatColor(lod);
    float whiteMix = 0.32 * clamp((aniso - 1.0) / (IT_MAX_ANISO - 1.0), 0.0, 1.0);
    return mix(heat, vec3(1.0), whiteMix);
}

// ---------------------------------------------------------------------------
// Studio backdrop + shading helpers
// ---------------------------------------------------------------------------

vec3 itBackground(vec3 rd) {
    vec3 top = vec3(0.0025, 0.0045, 0.0105);
    vec3 horizon = vec3(0.0100, 0.0170, 0.0250);
    float h = clamp(rd.y * 1.9, 0.0, 1.0);
    vec3 col = mix(horizon, top, smoothstep(0.0, 0.7, h));
    float glow = max(dot(normalize(vec3(rd.x, rd.y * 1.4, rd.z)), vec3(0.0, 0.0, -1.0)), 0.0);
    col += vec3(0.030, 0.045, 0.058) * pow(glow, 12.0);
    col += vec3(0.006, 0.010, 0.014) * pow(glow, 2.0);
    return col;
}

vec3 itStudioEnv(vec3 rd) {
    vec3 d = normalize(rd);
    float y = d.y;
    vec3 col = mix(vec3(0.060, 0.072, 0.090), vec3(0.20, 0.23, 0.28), smoothstep(-0.1, 0.85, y));
    col = mix(col, vec3(0.070, 0.080, 0.095), smoothstep(0.0, -0.6, y));
    vec3 k1 = normalize(vec3(-0.40, 0.68, 0.61));
    float c1 = dot(d, k1);
    col += vec3(2.8, 2.65, 2.45) * smoothstep(0.82, 0.95, c1);
    col += vec3(1.4, 1.35, 1.25) * smoothstep(0.95, 0.994, c1);
    col += vec3(0.28, 0.33, 0.40) * smoothstep(0.45, 0.97, dot(d, normalize(vec3(0.10, 0.08, 0.99))));
    col += vec3(0.70, 0.95, 1.25) * smoothstep(0.86, 0.985, dot(d, normalize(vec3(0.86, 0.14, 0.48))));
    return col;
}

float itD_GGX(float ndh, float a) {
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (IT_PI * d * d + 1.0e-7);
}

float itG1(float ndx, float k) {
    return ndx / (ndx * (1.0 - k) + k + 1.0e-7);
}

vec3 itF_Schlick(vec3 f0, float u) {
    return f0 + (vec3(1.0) - f0) * pow(clamp(1.0 - u, 0.0, 1.0), 5.0);
}

vec3 itShadeDielectric(vec3 base, float roughness, float envStrength,
                       vec3 nIn, vec3 vIn, float ao) {
    vec3 N = normalize(nIn);
    vec3 V = normalize(vIn);
    vec3 L = IT_LIGHT_DIR;
    vec3 H = normalize(L + V);
    float ndl = max(dot(N, L), 0.0);
    float ndv = max(dot(N, V), 0.001);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);

    vec3 f0 = vec3(0.04);
    float r = clamp(roughness, 0.04, 1.0);
    float a = r * r;
    float D = itD_GGX(ndh, a);
    float k = (r + 1.0) * (r + 1.0) / 8.0;
    float G = itG1(ndl, k) * itG1(ndv, k);
    vec3 F = itF_Schlick(f0, vdh);
    vec3 spec = (D * G) * F / (4.0 * ndl * ndv + 1.0e-4);

    vec3 diffuse = base / IT_PI;
    vec3 direct = (diffuse + spec) * IT_KEY_LIGHT * ndl;

    vec3 ambLight = mix(vec3(0.050, 0.062, 0.080), vec3(0.18, 0.21, 0.25),
                        clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 ambient = base * ambLight;

    vec3 Lf = normalize(vec3(0.72, 0.26, 0.60));
    vec3 fill = base * vec3(0.18, 0.22, 0.28) * max(dot(N, Lf), 0.0);

    vec3 R = reflect(-V, N);
    vec3 refl = itStudioEnv(R) * itF_Schlick(f0, ndv) * envStrength;

    return (direct + ambient + fill + refl) * ao;
}

// ---------------------------------------------------------------------------
// Analytic scene: floor, sphere + pedestal, framed panel
// ---------------------------------------------------------------------------

vec3 itRotateY(vec3 p, float angle) {
    float c = cos(angle);
    float s = sin(angle);
    return vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
}

bool itIntersectSphere(vec3 ro, vec3 rd, vec3 center, float radius,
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

bool itIntersectCylinder(vec3 ro, vec3 rd, vec2 centerXZ, float radius,
                         float y0, float y1, out float tOut, out vec3 nOut, out int subOut) {
    float bestT = 1.0e20;
    vec3 bestN = vec3(0.0, 1.0, 0.0);
    int bestSub = -1;

    vec2 oc = ro.xz - centerXZ;
    vec2 d = rd.xz;
    float a = dot(d, d);
    if (a > 1.0e-8) {
        float b = dot(oc, d);
        float c = dot(oc, oc) - radius * radius;
        float disc = b * b - a * c;
        if (disc > 0.0) {
            float s = sqrt(disc);
            float t0 = (-b - s) / a;
            float t1 = (-b + s) / a;
            for (int k = 0; k < 2; ++k) {
                float t = (k == 0) ? t0 : t1;
                if (t > 1.0e-4 && t < bestT) {
                    float y = ro.y + rd.y * t;
                    if (y >= y0 && y <= y1) {
                        vec3 p = ro + rd * t;
                        vec3 n = normalize(vec3(p.x - centerXZ.x, 0.0, p.z - centerXZ.y));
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
            float px = ro.x + rd.x * t - centerXZ.x;
            float pz = ro.z + rd.z * t - centerXZ.y;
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
            float px = ro.x + rd.x * t - centerXZ.x;
            float pz = ro.z + rd.z * t - centerXZ.y;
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

// Thin framed panel (OBB rotated around Y).
bool itIntersectPanel(vec3 ro, vec3 rd, out float tOut, out vec3 nOut, out vec3 localPOut) {
    vec3 lo = itRotateY(ro - IT_PANEL_CENTER, -IT_PANEL_YAW);
    vec3 ld = itRotateY(rd, -IT_PANEL_YAW);
    vec3 halfExt = vec3(IT_PANEL_HALF.x, IT_PANEL_HALF.y, IT_PANEL_HALF_DEPTH);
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
    tOut = tNear;
    nOut = normalize(itRotateY(ln, IT_PANEL_YAW));
    localPOut = lo + ld * tNear;
    return true;
}

void itTraceScene(vec3 ro, vec3 rd, out ItHit hit) {
    hit.t = 1.0e20;
    hit.p = vec3(0.0);
    hit.n = vec3(0.0, 1.0, 0.0);
    hit.kind = IT_KIND_NONE;
    hit.localP = vec3(0.0);

    if (rd.y < -1.0e-6) {
        float t = -ro.y / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t;
            hit.kind = IT_KIND_FLOOR;
            hit.p = ro + rd * t;
            hit.n = vec3(0.0, 1.0, 0.0);
        }
    }

    {
        float t;
        vec3 n;
        int sub;
        if (itIntersectCylinder(ro, rd, IT_PEDESTAL_CENTER_XZ, IT_PEDESTAL_RADIUS,
                                0.0, IT_PEDESTAL_HEIGHT, t, n, sub) &&
            t > 1.0e-4 && t < hit.t) {
            hit.t = t;
            hit.kind = IT_KIND_PEDESTAL;
            hit.p = ro + rd * t;
            hit.n = n;
        }
    }

    {
        float t;
        vec3 n;
        if (itIntersectSphere(ro, rd, IT_SPHERE_CENTER, IT_SPHERE_RADIUS, t, n) && t < hit.t) {
            hit.t = t;
            hit.kind = IT_KIND_SPHERE;
            hit.p = ro + rd * t;
            hit.n = n;
        }
    }

    {
        float t;
        vec3 n;
        vec3 lp;
        if (itIntersectPanel(ro, rd, t, n, lp) && t < hit.t) {
            hit.t = t;
            hit.p = ro + rd * t;
            hit.n = n;
            hit.localP = lp;
            float imgHalfX = IT_PANEL_HALF.x - IT_PANEL_BORDER;
            float imgHalfY = IT_PANEL_HALF.y - IT_PANEL_BORDER;
            bool front = lp.z > 0.0;
            bool inside = abs(lp.x) <= imgHalfX && abs(lp.y) <= imgHalfY;
            hit.kind = (front && inside) ? IT_KIND_PANEL_IMAGE : IT_KIND_PANEL_FRAME;
        }
    }
}

// PBRT texture mapping (s, t) with t up. Returns false for non-image
// materials (dark pedestal / frame).
bool itSurfaceUv(ItHit hit, vec3 p, out vec2 uv) {
    if (hit.kind == IT_KIND_FLOOR) {
        uv = vec2(p.x * IT_FLOOR_TILE_SCALE + 0.17,
                  p.z * IT_FLOOR_TILE_SCALE + 0.27);
        return true;
    }
    if (hit.kind == IT_KIND_SPHERE) {
        vec3 q = normalize(p - IT_SPHERE_CENTER);
        float phi = atan(q.x, q.z);
        float theta = acos(clamp(q.y, -1.0, 1.0));
        uv = vec2(phi / IT_TWO_PI + 0.5, 1.0 - theta / IT_PI);
        return true;
    }
    if (hit.kind == IT_KIND_PANEL_IMAGE) {
        vec3 lp = itRotateY(p - IT_PANEL_CENTER, -IT_PANEL_YAW);
        float imgHalfX = IT_PANEL_HALF.x - IT_PANEL_BORDER;
        float imgHalfY = IT_PANEL_HALF.y - IT_PANEL_BORDER;
        uv = vec2(0.5 + lp.x / (2.0 * imgHalfX),
                  0.5 + lp.y / (2.0 * imgHalfY));
        return true;
    }
    uv = vec2(0.0);
    return false;
}

vec3 itRayDir(vec2 uv) {
    vec4 world = scene.inverseViewProj * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(world.xyz / world.w - scene.cameraPosition.xyz);
}

// Neighbor-pixel ray intersected with the tangent plane at the primary hit
// (PBRT surface differentials, Chapter 10.1).
bool itNeighborPoint(vec3 ro, vec3 dirN, ItHit hit, out vec3 pOut) {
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
    if (len > 6.0) {
        dp *= 6.0 / len;
    }
    pOut = hit.p + dp;
    return true;
}

float itFloorAO(vec3 p) {
    float ao = 1.0;
    vec2 pc = p.xz - IT_PEDESTAL_CENTER_XZ;
    float dp = length(pc);
    ao *= 1.0 - 0.58 * (1.0 - smoothstep(IT_PEDESTAL_RADIUS, IT_PEDESTAL_RADIUS + 0.42, dp));

    vec2 rel = p.xz - IT_PANEL_CENTER.xz;
    float cs = cos(-IT_PANEL_YAW);
    float sn = sin(-IT_PANEL_YAW);
    vec2 q = vec2(cs * rel.x + sn * rel.y, -sn * rel.x + cs * rel.y);
    vec2 d2 = max(abs(q) - vec2(IT_PANEL_HALF.x, 0.05), 0.0);
    float dpanel = length(d2);
    ao *= 1.0 - 0.50 * (1.0 - smoothstep(0.0, 0.32, dpanel));
    return ao;
}

vec3 itShadeFrame(vec3 vIn, ItHit hit, vec3 nIn) {
    vec3 base = vec3(0.014, 0.018, 0.028);
    // Thin gold lip around the image on the front face.
    if (hit.localP.z > 0.0) {
        float imgHalfX = IT_PANEL_HALF.x - IT_PANEL_BORDER;
        float imgHalfY = IT_PANEL_HALF.y - IT_PANEL_BORDER;
        float dx = max(abs(hit.localP.x) - imgHalfX, 0.0);
        float dy = max(abs(hit.localP.y) - imgHalfY, 0.0);
        float edge = max(dx, dy);
        if (edge < 0.012) {
            base = vec3(0.55, 0.36, 0.09);
        }
    }
    return itShadeDielectric(base, 0.34, 0.45, nIn, vIn, 1.0);
}

vec3 itShadePedestal(vec3 nIn, vec3 vIn, vec3 p) {
    vec3 base = vec3(0.032, 0.040, 0.054);
    float ao = 1.0;
    if (nIn.y > 0.5) {
        vec2 rel = p.xz - IT_SPHERE_CENTER.xz;
        float r = length(rel);
        ao = mix(0.50, 1.0, smoothstep(IT_SPHERE_RADIUS - 0.04, IT_SPHERE_RADIUS + 0.12, r));
        float rim = smoothstep(IT_PEDESTAL_RADIUS - 0.055, IT_PEDESTAL_RADIUS - 0.02, r);
        base = mix(base, vec3(0.24, 0.17, 0.06), rim * 0.78);
    } else {
        float rim = smoothstep(IT_PEDESTAL_HEIGHT - 0.03, IT_PEDESTAL_HEIGHT - 0.005, p.y);
        base = mix(base, vec3(0.22, 0.16, 0.055), rim * 0.70);
    }
    return itShadeDielectric(base, 0.38, 0.45, nIn, vIn, ao);
}

vec3 itShadeRay(vec2 localUv, int filterMode, int wrapMode, float texScale,
                bool invert, bool debugView, bool bumpOn, vec2 screenDx, vec2 screenDy) {
    vec3 ro = scene.cameraPosition.xyz;
    vec2 cuv = clamp(localUv, vec2(0.0), vec2(1.0));
    vec3 rd = itRayDir(cuv);

    ItHit hit;
    itTraceScene(ro, rd, hit);

    if (hit.kind == IT_KIND_NONE) {
        return itBackground(rd);
    }

    vec3 V = normalize(ro - hit.p);
    if (hit.kind == IT_KIND_PEDESTAL) {
        return itShadePedestal(hit.n, V, hit.p);
    }
    if (hit.kind == IT_KIND_PANEL_FRAME) {
        return itShadeFrame(V, hit, hit.n);
    }

    // Image-textured surface: compute mapping and its differentials from
    // neighboring pixel rays on the tangent plane.
    vec2 uv = vec2(0.0);
    itSurfaceUv(hit, hit.p, uv);
    vec2 duvdx = vec2(0.15, 0.0);
    vec2 duvdy = vec2(0.0, 0.15);
    vec3 pnx;
    vec3 pny;
    vec3 rdX = itRayDir(clamp(cuv + screenDx, vec2(0.0), vec2(1.0)));
    vec3 rdY = itRayDir(clamp(cuv + screenDy, vec2(0.0), vec2(1.0)));
    if (itNeighborPoint(ro, rdX, hit, pnx)) {
        vec2 uvx;
        itSurfaceUv(hit, pnx, uvx);
        duvdx = uvx - uv;
    }
    if (itNeighborPoint(ro, rdY, hit, pny)) {
        vec2 uvy;
        itSurfaceUv(hit, pny, uvy);
        duvdy = uvy - uv;
    }

    if (debugView) {
        return itFootprintDebug(duvdx, duvdy);
    }

    vec3 base = itImageTexture(uv, duvdx, duvdy, filterMode, wrapMode, texScale, invert);
    if (hit.kind == IT_KIND_FLOOR) {
        float ao = itFloorAO(hit.p);
        if (bumpOn) {
            // PBRT 10.5.4 BumpMap() on the floor tile parameterisation:
            // s = x*S + c1, t = z*S + c2  =>  dpdu = +x/S, dpdv = +z/S.
            const float S = IT_FLOOR_TILE_SCALE;
            float h0 = itHeightAt(uv, duvdx, duvdy, wrapMode);
            float du = 0.5 * (abs(duvdx.x) + abs(duvdy.x));
            float dv = 0.5 * (abs(duvdx.y) + abs(duvdy.y));
            if (du < 0.0005) du = 0.0005;
            if (dv < 0.0005) dv = 0.0005;
            du = min(du, 0.03);
            dv = min(dv, 0.03);
            float hu = itHeightAt(uv + vec2(du, 0.0), duvdx, duvdy, wrapMode);
            float hv = itHeightAt(uv + vec2(0.0, dv), duvdx, duvdy, wrapMode);
            vec3 dpdu = vec3(1.0 / S, 0.0, 0.0);
            vec3 dpdv = vec3(0.0, 0.0, 1.0 / S);
            vec3 dpduP = dpdu + ((hu - h0) * IT_BUMP_SCALE / du) * hit.n;
            vec3 dpdvP = dpdv + ((hv - h0) * IT_BUMP_SCALE / dv) * hit.n;
            vec3 Nb = normalize(cross(dpdvP, dpduP));

            // Recessed grout lines are rougher and slightly self-occluded;
            // raised glazed tile surfaces are smoother and glossier.
            base *= mix(0.64, 1.0, smoothstep(0.22, 0.55, h0));
            float rough = mix(0.55, 0.30, smoothstep(0.25, 0.62, h0));
            return itShadeDielectric(base, rough, 0.60, Nb, V, ao);
        }
        return itShadeDielectric(base, 0.46, 0.35, hit.n, V, ao);
    }
    if (hit.kind == IT_KIND_SPHERE) {
        return itShadeDielectric(base, 0.18, 0.65, hit.n, V, 1.0);
    }
    return itShadeDielectric(base, 0.42, 0.30, hit.n, V, 1.0);
}

vec3 imagetexShadeScene() {
    int viewMode = int(clamp(pc.specular + 0.5, 0.0, 5.0));
    int wrapMode = int(clamp(pc.roughness + 0.5, 0.0, 2.0));
    float texScale = max(pc.metallic, 0.0);
    bool invert = pc.emissive > 0.5;
    bool bumpOn = pc.transmission > 0.5;
    vec2 uv = clamp(vUV, vec2(0.0), vec2(1.0));

    if (viewMode == IT_VIEW_GRID) {
        // 2x2 comparison grid: top-left Point, top-right Bilinear,
        // bottom-left Trilinear, bottom-right EWA (uv.y = 1 at screen top).
        bool right = uv.x >= 0.5;
        bool top = uv.y >= 0.5;
        vec2 local = vec2(right ? uv.x * 2.0 - 1.0 : uv.x * 2.0,
                          top ? uv.y * 2.0 - 1.0 : uv.y * 2.0);
        int filterSel = top ? (right ? IT_FILTER_BILINEAR : IT_FILTER_POINT)
                            : (right ? IT_FILTER_EWA : IT_FILTER_TRILINEAR);
        // One grid texel step covers two screen pixels; local derivative is 2x.
        vec2 dx = dFdx(uv) * 2.0;
        vec2 dy = dFdy(uv) * 2.0;
        return itShadeRay(local, filterSel, wrapMode, texScale, invert, false, bumpOn, dx, dy);
    }

    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    if (viewMode == IT_VIEW_DEBUG) {
        return itShadeRay(uv, IT_FILTER_EWA, wrapMode, texScale, invert, true, bumpOn, dx, dy);
    }
    int filterSel = clamp(viewMode - 1, 0, 3);
    return itShadeRay(uv, filterSel, wrapMode, texScale, invert, false, bumpOn, dx, dy);
}
