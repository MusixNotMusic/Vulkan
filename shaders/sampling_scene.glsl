// PBR Book Chapter 8 — single-scene sampling comparison
// (included by shaders/scene.frag; uses the scene/push-constant globals).
//
// One fixed analytic Cornell-style gallery room (colored side walls, checker
// floor, ceiling area light, matte sphere + gloss-gold sphere + chrome sphere)
// is ray traced with eight Monte Carlo strategies, all sharing the same
// camera, geometry, materials, light, path length and SPP budget:
//   0 Uniform random hemisphere sampling
//   1 Stratified / jittered hemisphere sampling
//   2 Low-discrepancy Halton (2,3) hemisphere sampling
//   3 Low-discrepancy 2D Sobol (Gray code, Cranley-Patterson rotated)
//   4 Low-discrepancy Hammersley (i/N, radical inverse base 2)
//   5 Cosine-weighted hemisphere sampling (importance sampling)
//   6 Area-light next-event estimation (NEE) + cosine BSDF continuation
//   7 Multiple importance sampling (balance heuristic, NEE + BSDF)
//
// The App displays a 4x2 grid (or one solo method) and controls SPP / seed via
// MATERIAL_PBR_SAMPLING_SCENE fields:
//   pc.baseColor.a = SPP (1 / 4 / 16 / 64)
//   pc.specular    = 0 grid, 1..8 solo method
//   pc.roughness   = deterministic seed

const int SAMP_MAT_FLOOR = 0;
const int SAMP_MAT_CEIL = 1;
const int SAMP_MAT_BACK = 2;
const int SAMP_MAT_LEFT = 3;
const int SAMP_MAT_RIGHT = 4;
const int SAMP_MAT_MATTE = 5;
const int SAMP_MAT_GLOSS = 6;
const int SAMP_MAT_CHROME = 7;
const int SAMP_MAT_LIGHT = 8;

const float SAMP_BAR_FRACTION = 0.085;
const float SAMP_HEADER_FRACTION = 0.075;
const float SAMP_LIGHT_Y = 1.995;
const vec2 SAMP_LIGHT_HALF = vec2(0.56, 0.52);
const vec3 SAMP_LIGHT_CENTER = vec3(0.0, SAMP_LIGHT_Y, -0.22);
const float SAMP_LIGHT_AREA = 4.0 * SAMP_LIGHT_HALF.x * SAMP_LIGHT_HALF.y;
const vec3 SAMP_LIGHT_EMISSION = vec3(10.8, 10.0, 8.9);

// Analytic spheres: large matte ceramic (left), gold gloss lobe (right) and a
// small chrome mirror sphere in front. All intersections stay closed-form.
const vec3 SAMP_MATTE_CENTER = vec3(-0.43, 0.43, -0.16);
const float SAMP_MATTE_RADIUS = 0.43;
const vec3 SAMP_GLOSS_CENTER = vec3(0.43, 0.35, 0.20);
const float SAMP_GLOSS_RADIUS = 0.35;
const vec3 SAMP_CHROME_CENTER = vec3(0.02, 0.17, 0.58);
const float SAMP_CHROME_RADIUS = 0.17;
const float SAMP_GLOSS_PHONG = 220.0;

const int SAMP_MAX_BOUNCES = 2;

struct SampHit {
    float t;
    vec3 p;
    vec3 n;
    int mat;
};

// ---------------------------------------------------------------------------
// Deterministic per-pixel / per-sample RNG + low-discrepancy sequences
// ---------------------------------------------------------------------------
uint sampHash(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float sampRandom(uint seed, ivec2 pix, int sampleIdx, int dim, int channel) {
    uint h = seed * 0x9E3779B1u;
    h ^= uint(pix.x) * 0x85EBCA77u;
    h ^= uint(pix.y) * 0xC2B2AE3Du;
    h ^= uint(sampleIdx) * 0x27D4EB2Fu;
    h ^= uint(dim * 2 + channel + 1) * 0x165667B1u;
    h = sampHash(h);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

int sampPrimeInt(int index) {
    int i = index % 16;
    if (i < 0) i += 16;
    if (i == 0) return 2;
    if (i == 1) return 3;
    if (i == 2) return 5;
    if (i == 3) return 7;
    if (i == 4) return 11;
    if (i == 5) return 13;
    if (i == 6) return 17;
    if (i == 7) return 19;
    if (i == 8) return 23;
    if (i == 9) return 29;
    if (i == 10) return 31;
    if (i == 11) return 37;
    if (i == 12) return 41;
    if (i == 13) return 47;
    if (i == 14) return 53;
    return 59;
}

float sampRadicalInverse(int n, int base) {
    float invBase = 1.0 / float(base);
    float inv = invBase;
    float result = 0.0;
    for (int k = 0; k < 32; ++k) {
        if (n <= 0) {
            break;
        }
        int digit = n % base;
        result += float(digit) * inv;
        n /= base;
        inv *= invBase;
    }
    return result;
}

// 2D Sobol direction numbers (32-bit, Joe-Kuo / standard Gray-code sequence):
//   dim 0: V0[k] = 0x80000000 >> k
//   dim 1: V1[0..7] below (0.5, 0.75, 0.625, 0.9375, 0.53125, 0.796875,
//                         0.6640625, 0.99609375)
const uint SAMP_SOBOL_V0[8] = uint[8](
    0x80000000u, 0x40000000u, 0x20000000u, 0x10000000u,
    0x08000000u, 0x04000000u, 0x02000000u, 0x01000000u);
const uint SAMP_SOBOL_V1[8] = uint[8](
    0x80000000u, 0xC0000000u, 0xA0000000u, 0xF0000000u,
    0x88000000u, 0xCC000000u, 0xAA000000u, 0xFF000000u);

// Standard 2D Sobol point using Gray code and the precomputed direction
// numbers. index = 0..127 maps to the standard Sobol points n = 0..127
// (n = 0 is the origin, shifted away per pixel by Cranley-Patterson rotation
// in sampSample2D).
vec2 sampSobol2D(int index) {
    uint n = uint(max(index, 0));
    uint g = n ^ (n >> 1u);
    uint x = 0u;
    uint y = 0u;
    for (int k = 0; k < 8; ++k) {
        if ((g & (1u << uint(k))) != 0u) {
            x ^= SAMP_SOBOL_V0[k];
            y ^= SAMP_SOBOL_V1[k];
        }
    }
    // Direction numbers have 24+ trailing zero bits for k <= 7; shifting right
    // by 8 gives exact 24-bit fractions representable in float.
    return vec2(float(x >> 8u), float(y >> 8u)) * (1.0 / 16777216.0);
}

// Classic 2D Hammersley: (i / N, radicalInverseBase2(i)).
vec2 sampHammersley2D(int sampleIdx, int spp) {
    float u = float(sampleIdx) / float(max(spp, 1));
    float v = sampRadicalInverse(sampleIdx, 2);
    return vec2(u, v);
}

// Returns a 2D sample in [0,1)^2 for the requested sampling strategy/dimension.
// Methods 5..7 use independent uniform random numbers (the method difference is
// in the BSDF/light importance-sampling strategy, not the 2D pattern).
vec2 sampSample2D(int method, int spp, int sampleIdx, int dim, ivec2 pix, uint seed) {
    if (method == 1) {
        int m = max(int(sqrt(float(spp)) + 0.5), 1);
        int col = sampleIdx % m;
        int row = (sampleIdx / m) % m;
        float jx = sampRandom(seed, pix, sampleIdx, dim, 0);
        float jy = sampRandom(seed, pix, sampleIdx, dim, 1);
        return vec2((float(col) + jx) / float(m), (float(row) + jy) / float(m));
    }
    if (method == 2) {
        int baseU = sampPrimeInt(dim * 2);
        int baseV = sampPrimeInt(dim * 2 + 1);
        float vx = sampRadicalInverse(sampleIdx + 1, baseU);
        float vy = sampRadicalInverse(sampleIdx + 1, baseV);
        // Cranley-Patterson rotation per pixel (constant over the sample index).
        float rx = sampRandom(seed, pix, 0, dim, 0);
        float ry = sampRandom(seed, pix, 0, dim, 1);
        return fract(vec2(vx, vy) + vec2(rx, ry));
    }
    if (method == 3) {
        vec2 v = sampSobol2D(sampleIdx);
        // Cranley-Patterson rotation per pixel / dimension pair.
        float rx = sampRandom(seed, pix, 0, dim, 0);
        float ry = sampRandom(seed, pix, 0, dim, 1);
        return fract(v + vec2(rx, ry));
    }
    if (method == 4) {
        vec2 v = sampHammersley2D(sampleIdx, spp);
        // Cranley-Patterson rotation per pixel / dimension pair.
        float rx = sampRandom(seed, pix, 0, dim, 0);
        float ry = sampRandom(seed, pix, 0, dim, 1);
        return fract(v + vec2(rx, ry));
    }
    return vec2(sampRandom(seed, pix, sampleIdx, dim, 0),
                sampRandom(seed, pix, sampleIdx, dim, 1));
}

// ---------------------------------------------------------------------------
// Geometry + material
// ---------------------------------------------------------------------------
void sampOnb(vec3 n, out vec3 b1, out vec3 b2) {
    float s = (n.z >= 0.0) ? 1.0 : -1.0;
    float a = -1.0 / (s + n.z);
    float b = n.x * n.y * a;
    b1 = vec3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    b2 = vec3(b, s + n.y * n.y * a, -n.y);
}

vec3 sampUniformHemisphere(vec3 n, vec2 u) {
    // z uniform in [0,1], phi uniform -> uniform solid-angle density 1/(2*pi).
    float z = clamp(u.x, 0.0, 1.0);
    float r = sqrt(max(0.0, 1.0 - z * z));
    float phi = 2.0 * PI * u.y;
    vec3 b1;
    vec3 b2;
    sampOnb(n, b1, b2);
    return normalize(b1 * (r * cos(phi)) + b2 * (r * sin(phi)) + n * z);
}

vec3 sampCosineHemisphere(vec3 n, vec2 u) {
    // Cosine-weighted hemisphere: pdf(wi) = cos(theta) / pi.
    float r = sqrt(clamp(u.x, 0.0, 1.0));
    float phi = 2.0 * PI * u.y;
    float z = sqrt(max(0.0, 1.0 - u.x));
    vec3 b1;
    vec3 b2;
    sampOnb(n, b1, b2);
    return normalize(b1 * (r * cos(phi)) + b2 * (r * sin(phi)) + n * z);
}

vec3 sampGlossF0() {
    return vec3(0.98, 0.76, 0.38);
}

vec3 sampChromeF0() {
    return vec3(0.90, 0.94, 0.99);
}

vec3 sampGlossReflect(vec3 n, vec3 wo) {
    return normalize(2.0 * dot(n, wo) * n - wo);
}

float sampCosinePowerPdf(float cosTheta, float p) {
    return (p + 1.0) / (2.0 * PI) * pow(max(cosTheta, 0.0), p);
}

bool sampSampleGloss(vec3 n, vec3 wo, vec2 u, out vec3 wi, out float pdf) {
    float p = SAMP_GLOSS_PHONG;
    vec3 R = sampGlossReflect(n, wo);
    float cosT = pow(clamp(u.x, 0.0, 1.0), 1.0 / (p + 1.0));
    float sinT = sqrt(max(0.0, 1.0 - cosT * cosT));
    float phi = 2.0 * PI * u.y;
    vec3 b1;
    vec3 b2;
    sampOnb(R, b1, b2);
    wi = normalize(b1 * (sinT * cos(phi)) + b2 * (sinT * sin(phi)) + R * cosT);
    pdf = sampCosinePowerPdf(dot(wi, R), p);
    return dot(wi, n) > 1.0e-4;
}

float sampGlossPdf(vec3 n, vec3 wo, vec3 wi) {
    if (dot(wi, n) <= 0.0) {
        return 0.0;
    }
    vec3 R = sampGlossReflect(n, wo);
    return sampCosinePowerPdf(dot(wi, R), SAMP_GLOSS_PHONG);
}

vec3 sampDiffuseAlbedo(int mat, vec3 p) {
    if (mat == SAMP_MAT_FLOOR) {
        // 0.5 m checker tiles: warm stone / deep slate.
        int ix = int(floor((p.x + 1.0) * 2.0));
        int iz = int(floor((p.z + 1.0) * 2.0));
        int parity = (ix + iz) & 1;
        return (parity == 0) ? vec3(0.80, 0.77, 0.70) : vec3(0.14, 0.18, 0.25);
    }
    if (mat == SAMP_MAT_CEIL) {
        // Dark trim frame around the emissive ceiling panel.
        vec2 d = abs(p.xz - SAMP_LIGHT_CENTER.xz);
        float margin = max(d.x - SAMP_LIGHT_HALF.x, d.y - SAMP_LIGHT_HALF.y);
        if (margin < 0.055) {
            return vec3(0.09, 0.10, 0.13);
        }
        return vec3(0.42, 0.44, 0.48);
    }
    if (mat == SAMP_MAT_BACK) {
        // Warm plaster back wall with a darker lower wainscot and wood trim.
        if (abs(p.y - 0.32) < 0.015) {
            return vec3(0.28, 0.22, 0.18);
        }
        if (p.y < 0.32) {
            return vec3(0.60, 0.56, 0.50);
        }
        return vec3(0.78, 0.75, 0.67);
    }
    if (mat == SAMP_MAT_LEFT) {
        return vec3(0.68, 0.10, 0.08);
    }
    if (mat == SAMP_MAT_RIGHT) {
        return vec3(0.08, 0.52, 0.20);
    }
    if (mat == SAMP_MAT_MATTE) {
        return vec3(0.84, 0.81, 0.75);
    }
    if (mat == SAMP_MAT_GLOSS) {
        return sampGlossF0();
    }
    if (mat == SAMP_MAT_CHROME) {
        return sampChromeF0();
    }
    return vec3(0.0);
}

bool sampIsLightRect(vec3 p) {
    vec2 d = abs(p.xz - SAMP_LIGHT_CENTER.xz);
    return d.x <= SAMP_LIGHT_HALF.x && d.y <= SAMP_LIGHT_HALF.y;
}

bool sampIntersectSphere(vec3 ro, vec3 rd, vec3 center, float radius, float maxT,
                         out float outT, out vec3 outN) {
    vec3 oc = ro - center;
    float b = dot(oc, rd);
    float c = dot(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc <= 0.0) {
        return false;
    }
    float t = -b - sqrt(disc);
    if (t <= 1.0e-4 || t >= maxT) {
        return false;
    }
    outT = t;
    outN = normalize((ro + rd * t) - center);
    return true;
}

bool sampIntersect(vec3 ro, vec3 rd, out SampHit hit) {
    hit.t = 1.0e20;
    hit.p = vec3(0.0);
    hit.n = vec3(0.0, 1.0, 0.0);
    hit.mat = -1;

    float t;
    vec3 p;

    // Floor y = 0 (inward normal +Y).
    if (rd.y < -1.0e-6) {
        t = -ro.y / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            if (abs(p.x) <= 1.0001 && p.z >= -1.0001 && p.z <= 1.0001) {
                hit.t = t; hit.p = p; hit.n = vec3(0.0, 1.0, 0.0); hit.mat = SAMP_MAT_FLOOR;
            }
        }
    }

    // Ceiling y = 2 (inward normal -Y); light rectangle area emits.
    if (rd.y > 1.0e-6) {
        t = (2.0 - ro.y) / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            if (abs(p.x) <= 1.0001 && p.z >= -1.0001 && p.z <= 1.0001) {
                hit.t = t; hit.p = p; hit.n = vec3(0.0, -1.0, 0.0);
                hit.mat = sampIsLightRect(p) ? SAMP_MAT_LIGHT : SAMP_MAT_CEIL;
            }
        }
    }

    // Back wall z = -1 (inward normal +Z).
    if (rd.z < -1.0e-6) {
        t = (-1.0 - ro.z) / rd.z;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            if (abs(p.x) <= 1.0001 && p.y >= -0.0001 && p.y <= 2.0001) {
                hit.t = t; hit.p = p; hit.n = vec3(0.0, 0.0, 1.0); hit.mat = SAMP_MAT_BACK;
            }
        }
    }

    // Left wall x = -1 (red, inward normal +X).
    if (rd.x < -1.0e-6) {
        t = (-1.0 - ro.x) / rd.x;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            if (p.y >= -0.0001 && p.y <= 2.0001 && p.z >= -1.0001 && p.z <= 1.0001) {
                hit.t = t; hit.p = p; hit.n = vec3(1.0, 0.0, 0.0); hit.mat = SAMP_MAT_LEFT;
            }
        }
    }

    // Right wall x = +1 (green, inward normal -X).
    if (rd.x > 1.0e-6) {
        t = (1.0 - ro.x) / rd.x;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            if (p.y >= -0.0001 && p.y <= 2.0001 && p.z >= -1.0001 && p.z <= 1.0001) {
                hit.t = t; hit.p = p; hit.n = vec3(-1.0, 0.0, 0.0); hit.mat = SAMP_MAT_RIGHT;
            }
        }
    }

    // Analytic spheres: matte ceramic, gold gloss lobe, chrome mirror.
    {
        float st;
        vec3 sn;
        if (sampIntersectSphere(ro, rd, SAMP_MATTE_CENTER, SAMP_MATTE_RADIUS, hit.t, st, sn)) {
            hit.t = st; hit.p = ro + rd * st; hit.n = sn; hit.mat = SAMP_MAT_MATTE;
        }
        if (sampIntersectSphere(ro, rd, SAMP_GLOSS_CENTER, SAMP_GLOSS_RADIUS, hit.t, st, sn)) {
            hit.t = st; hit.p = ro + rd * st; hit.n = sn; hit.mat = SAMP_MAT_GLOSS;
        }
        if (sampIntersectSphere(ro, rd, SAMP_CHROME_CENTER, SAMP_CHROME_RADIUS, hit.t, st, sn)) {
            hit.t = st; hit.p = ro + rd * st; hit.n = sn; hit.mat = SAMP_MAT_CHROME;
        }
    }

    return hit.mat >= 0;
}

bool sampVisible(vec3 p, vec3 lightPos) {
    vec3 d = lightPos - p;
    float dist = length(d);
    if (dist < 1.0e-5) {
        return false;
    }
    vec3 wi = d / dist;
    SampHit h;
    if (sampIntersect(p, wi, h)) {
        if (h.mat != SAMP_MAT_LIGHT) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Path integrators
// ---------------------------------------------------------------------------
vec3 sampTracePath(vec3 ro, vec3 rd, int method, int spp, int sampleIdx, ivec2 pix, uint seed) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    vec3 prevPos = vec3(0.0);
    float prevBsdfPdf = 0.0;
    bool prevSpecular = false;

    // Up to 3 scattering events + terminal hit (camera hit counts as bounce 0).
    for (int bounce = 0; bounce < SAMP_MAX_BOUNCES + 1; ++bounce) {
        SampHit hit;
        if (!sampIntersect(ro, rd, hit)) {
            break;
        }

        if (hit.mat == SAMP_MAT_LIGHT) {
            if (bounce == 0) {
                // Camera directly sees the emitter.
                radiance += throughput * SAMP_LIGHT_EMISSION;
            } else if (prevSpecular) {
                // A delta mirror reflection reached the light: NEE cannot
                // sample through a delta BSDF, so the BSDF path takes the full
                // emitted radiance for every strategy.
                radiance += throughput * SAMP_LIGHT_EMISSION;
            } else if (method == 7) {
                // MIS: BSDF-sampled path landed on the light; balance heuristic
                // weight against the light-sampling strategy.
                vec3 toL = hit.p - prevPos;
                float dist2 = max(dot(toL, toL), 1.0e-8);
                vec3 wi = toL / sqrt(dist2);
                float cosL = max(abs(dot(hit.n, wi)), 1.0e-4);
                float pdfLight = (1.0 / SAMP_LIGHT_AREA) * dist2 / cosL;
                float w = prevBsdfPdf / max(prevBsdfPdf + pdfLight, 1.0e-8);
                radiance += throughput * SAMP_LIGHT_EMISSION * w;
            } else if (method != 6) {
                // Pure BSDF path tracing: full contribution on light hit.
                radiance += throughput * SAMP_LIGHT_EMISSION;
            }
            // Method 6 (NEE without MIS) already accounted direct light at the
            // previous diffuse/glossy vertex; a BSDF-sampled ray hitting the
            // light is ignored.
            break;
        }

        if (bounce >= SAMP_MAX_BOUNCES) {
            break;
        }

        bool glossy = (hit.mat == SAMP_MAT_GLOSS);
        bool chrome = (hit.mat == SAMP_MAT_CHROME);
        vec3 n = normalize(hit.n);
        vec3 wo = -rd;
        if (dot(n, wo) < 0.0) {
            n = -n;
        }
        vec3 p = hit.p + n * 1.0e-3;

        if (chrome) {
            // Delta mirror: deterministic reflection, no NEE at this vertex.
            vec3 wi = normalize(reflect(rd, n));
            throughput *= sampChromeF0();
            prevSpecular = true;
            prevPos = p;
            prevBsdfPdf = 0.0;
            ro = p;
            rd = wi;
            continue;
        }
        prevSpecular = false;
        vec3 albedo = sampDiffuseAlbedo(hit.mat, hit.p);

        if (method <= 5) {
            // Pure BSDF sampling path tracer (no explicit light sampling):
            //   0 uniform random, 1 stratified, 2 Halton, 3 Sobol,
            //   4 Hammersley, 5 cosine-weighted hemisphere.
            vec2 u = sampSample2D(method, spp, sampleIdx, bounce, pix, seed);
            if (glossy) {
                vec3 wi;
                float pdf;
                if (!sampSampleGloss(n, wo, u, wi, pdf)) {
                    break;
                }
                throughput *= sampGlossF0();
                ro = p;
                rd = wi;
                continue;
            }
            vec3 wi;
            if (method != 5) {
                wi = sampUniformHemisphere(n, u);
                float cosT = max(dot(wi, n), 0.0);
                // rho/pi * cos / (1/(2*pi)) = 2 * rho * cos
                throughput *= albedo * (2.0 * cosT);
            } else {
                wi = sampCosineHemisphere(n, u);
                // rho/pi * cos / (cos/pi) = rho
                throughput *= albedo;
            }
            ro = p;
            rd = wi;
            continue;
        }

        // Method 6 (NEE) and 7 (MIS): explicit area-light sample at this vertex.
        vec2 ul = vec2(sampRandom(seed, pix, sampleIdx, bounce * 2, 0),
                       sampRandom(seed, pix, sampleIdx, bounce * 2, 1));
        vec3 lightP = SAMP_LIGHT_CENTER +
                      vec3((ul.x * 2.0 - 1.0) * SAMP_LIGHT_HALF.x, 0.0,
                           (ul.y * 2.0 - 1.0) * SAMP_LIGHT_HALF.y);
        vec3 toL = lightP - p;
        float dist2 = max(dot(toL, toL), 1.0e-8);
        float dist = sqrt(dist2);
        vec3 wiL = toL / dist;
        float cosS = dot(n, wiL);
        if (cosS > 0.0) {
            vec3 lightN = vec3(0.0, -1.0, 0.0);
            float cosL = max(abs(dot(lightN, wiL)), 1.0e-4);
            float pdfLight = (1.0 / SAMP_LIGHT_AREA) * dist2 / cosL;
            if (sampVisible(p, lightP)) {
                float pdfBsdf = glossy ? sampGlossPdf(n, wo, wiL) : (cosS / PI);
                // Reflection operator times cosine:
                //   diffuse: albedo/pi * cos
                //   glossy:  F0 * pdf_cos_power(wi around mirror direction)
                vec3 fcos = glossy ? (sampGlossF0() * pdfBsdf) : (albedo * (cosS / PI));
                float misW = 1.0;
                if (method == 7) {
                    misW = pdfLight / max(pdfLight + pdfBsdf, 1.0e-8);
                }
                radiance += throughput * SAMP_LIGHT_EMISSION * fcos * (misW / max(pdfLight, 1.0e-8));
            }
        }

        // BSDF continuation for indirect illumination (cosine for diffuse,
        // cosine-power lobe for the gloss-gold sphere).
        vec2 ub = vec2(sampRandom(seed, pix, sampleIdx, bounce * 2 + 1, 0),
                       sampRandom(seed, pix, sampleIdx, bounce * 2 + 1, 1));
        vec3 wi;
        float pdf = 0.0;
        if (glossy) {
            if (!sampSampleGloss(n, wo, ub, wi, pdf)) {
                break;
            }
            throughput *= sampGlossF0();
        } else {
            wi = sampCosineHemisphere(n, ub);
            float cosT = max(dot(wi, n), 0.0);
            pdf = cosT / PI;
            throughput *= albedo;
        }
        prevPos = p;
        prevBsdfPdf = pdf;
        ro = p;
        rd = wi;
    }
    return radiance;
}

vec3 samplingShadeScene() {
    vec2 uv = vUV;
    if (uv.y < SAMP_BAR_FRACTION) {
        return vec3(0.0);
    }

    float spp = clamp(pc.baseColor.a, 1.0, 64.0);
    int ns = int(spp + 0.5);
    int mode = int(clamp(pc.specular + 0.5, 0.0, 8.0));
    uint seed = uint(max(pc.roughness, 0.0) + 0.5);

    vec2 gridUv = vec2(uv.x, (uv.y - SAMP_BAR_FRACTION) / (1.0 - SAMP_BAR_FRACTION));
    vec2 tileUv;
    int method;
    if (mode == 0) {
        // 4x2 grid: row 0 = Uniform / Stratified / Halton / Sobol,
        //            row 1 = Hammersley / Cosine / NEE / MIS.
        vec2 tileCoord = vec2(gridUv.x * 4.0, gridUv.y * 2.0);
        tileUv = fract(tileCoord);
        int col = min(int(floor(tileCoord.x)), 3);
        int rowFromBottom = min(int(floor(tileCoord.y)), 1);
        int row = 1 - rowFromBottom;
        method = clamp(row * 4 + col, 0, 7);
    } else {
        tileUv = gridUv;
        method = clamp(mode - 1, 0, 7);
    }

    // Camera ray from the tile-local NDC. App builds inverseViewProj with the
    // tile aspect ratio, so every tile shows the exact same view.
    vec2 ndc = tileUv * 2.0 - 1.0;
    vec4 world = scene.inverseViewProj * vec4(ndc, 1.0, 1.0);
    vec3 ro = scene.cameraPosition.xyz;
    vec3 rd = normalize(world.xyz / world.w - ro);

    ivec2 pix = ivec2(gl_FragCoord.xy);
    vec3 sum = vec3(0.0);
    for (int s = 0; s < 64; ++s) {
        if (s >= ns) {
            break;
        }
        sum += sampTracePath(ro, rd, method, ns, s, pix, seed);
    }
    vec3 color = sum / float(ns);

    // Dark strip behind the tile caption (HUD text is drawn on top by App).
    float headerMask = smoothstep(1.0 - SAMP_HEADER_FRACTION,
                                  1.0 - SAMP_HEADER_FRACTION + 0.008, tileUv.y);
    vec3 frameColor = vec3(0.008, 0.011, 0.018);
    float mask = headerMask;
    if (mode == 0) {
        vec2 edge = min(tileUv, 1.0 - tileUv);
        float border = 1.0 - smoothstep(0.0, 0.0035, min(edge.x, edge.y));
        mask = max(mask, border);
    }
    color = mix(color, frameColor, mask);
    return color;
}
