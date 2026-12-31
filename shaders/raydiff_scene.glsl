// PBRT Chapter 10 — ray differentials for specular reflection & transmission
// (included by shaders/scene.frag; MATERIAL_PBR_RAYDIFF_SCENE branch).
//
// A fixed analytic gallery (textured room walls/floor/ceiling, ceiling light
// panel, a chrome mirror sphere and a dielectric glass sphere) is traced from
// per-pixel camera rays. Each ray carries two differential rays
//    Rx = (o + dxO, d + dxD),   Ry = (o + dyO, d + dyD)
// representing neighboring pixel samples. Texture lookup uses textureGrad with
// UV gradients derived from the surface-point differentials:
//   * Primary camera rays: differentials come from neighboring pixel rays.
//   * Surface hit: solve the perturbed ray / tangent-plane intersection
//       dp = dO + t*dD + dt*d,  n.dp = 0
//     to obtain the surface point footprint (dx/dy).
//   * Specular reflection (mirror & glass Fresnel reflection):
//       R  = d - 2(d.n)n
//       dR = dD - 2[(dD.n + d.dn)n + (d.n)dn]
//     with normal differential dn = (dp - n(n.dp)) / radius on spheres.
//   * Specular transmission (Snell refraction, unit normal N facing d):
//       T  = eta*d - (eta*c + ct)*N,  c = N.d, ct = sqrt(1 - eta^2(1-c^2))
//       dc = dN.d + N.dD
//       dT = eta*dD - (eta*dc + eta^2*c*dc/ct)*N - (eta*c + ct)*dN
//   * Mode 0: ray differentials ON -> textureGrad (hardware mip filtering).
//     Mode 1: OFF -> textureLod 0 (no footprint filtering, aliasing).
//     Mode 2: footprint debug heat-map (mip LOD from differential UV footprint).
//     Mode 3: rdFilteredTexture() anisotropic multi-tap mip filtering (PBRT
//             style ellipse footprint: minor axis -> LOD, major axis -> taps).
//
// Field mapping:
//   textureId = 512x512 RGBA8 repeat pattern texture with mip chain
//   pc.specular = 0 ON, 1 OFF, 2 footprint debug, 3 anisotropic filtered lookup

const int RD_MAT_FLOOR = 0;
const int RD_MAT_CEIL = 1;
const int RD_MAT_BACK = 2;
const int RD_MAT_LEFT = 3;
const int RD_MAT_RIGHT = 4;
const int RD_MAT_FRONT = 5;
const int RD_MAT_PANEL = 6;
const int RD_MAT_MIRROR = 7;
const int RD_MAT_GLASS = 8;

const vec3 RD_ROOM_MIN = vec3(-1.6, 0.0, -2.0);
const vec3 RD_ROOM_MAX = vec3(1.6, 2.4, 2.6);
const vec3 RD_MIRROR_CENTER = vec3(-0.62, 0.46, -0.45);
const float RD_MIRROR_RADIUS = 0.46;
const vec3 RD_GLASS_CENTER = vec3(0.64, 0.40, -0.02);
const float RD_GLASS_RADIUS = 0.40;
const float RD_GLASS_IOR = 1.5;
const vec2 RD_PANEL_MIN = vec2(-0.75, -1.25);
const vec2 RD_PANEL_MAX = vec2(0.75, 0.55);
const vec3 RD_PANEL_EMISSION = vec3(2.9, 2.75, 2.45);
const vec3 RD_CHROME_F0 = vec3(0.90, 0.93, 0.98);
const vec3 RD_GLASS_TINT = vec3(0.88, 0.95, 1.0);
const vec3 RD_LIGHT_DIR = normalize(vec3(-0.35, 0.80, 0.48));
const float RD_TEX_SIZE = 512.0;

const int RD_STACK = 24;
const int RD_MAX_DEPTH = 4;
const int RD_MAX_STEPS = 56;

struct RdRay {
    vec3 o;
    vec3 d;
    vec3 dxO;
    vec3 dxD;
    vec3 dyO;
    vec3 dyD;
};

struct RdHit {
    float t;
    vec3 p;
    vec3 n;
    int mat;
};

bool rdIntersectSphere(vec3 ro, vec3 rd, vec3 center, float radius, float maxT,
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
        t = -b + s;  // ray starts inside (used by glass internal paths)
    }
    if (t <= 1.0e-4 || t >= maxT) {
        return false;
    }
    tOut = t;
    nOut = normalize((ro + rd * t) - center);
    return true;
}

bool rdIntersect(vec3 ro, vec3 rd, out RdHit hit) {
    hit.t = 1.0e20;
    hit.p = vec3(0.0);
    hit.n = vec3(0.0, 1.0, 0.0);
    hit.mat = -1;

    float t;
    vec3 p;

    if (rd.y < -1.0e-6) {
        t = (RD_ROOM_MIN.y - ro.y) / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t; hit.p = ro + rd * t; hit.n = vec3(0.0, 1.0, 0.0); hit.mat = RD_MAT_FLOOR;
        }
    }
    if (rd.y > 1.0e-6) {
        t = (RD_ROOM_MAX.y - ro.y) / rd.y;
        if (t > 1.0e-4 && t < hit.t) {
            p = ro + rd * t;
            hit.t = t; hit.p = p; hit.n = vec3(0.0, -1.0, 0.0);
            bool inPanel = p.x >= RD_PANEL_MIN.x && p.x <= RD_PANEL_MAX.x &&
                           p.z >= RD_PANEL_MIN.y && p.z <= RD_PANEL_MAX.y;
            hit.mat = inPanel ? RD_MAT_PANEL : RD_MAT_CEIL;
        }
    }
    if (rd.z < -1.0e-6) {
        t = (RD_ROOM_MIN.z - ro.z) / rd.z;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t; hit.p = ro + rd * t; hit.n = vec3(0.0, 0.0, 1.0); hit.mat = RD_MAT_BACK;
        }
    }
    if (rd.z > 1.0e-6) {
        t = (RD_ROOM_MAX.z - ro.z) / rd.z;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t; hit.p = ro + rd * t; hit.n = vec3(0.0, 0.0, -1.0); hit.mat = RD_MAT_FRONT;
        }
    }
    if (rd.x < -1.0e-6) {
        t = (RD_ROOM_MIN.x - ro.x) / rd.x;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t; hit.p = ro + rd * t; hit.n = vec3(1.0, 0.0, 0.0); hit.mat = RD_MAT_LEFT;
        }
    }
    if (rd.x > 1.0e-6) {
        t = (RD_ROOM_MAX.x - ro.x) / rd.x;
        if (t > 1.0e-4 && t < hit.t) {
            hit.t = t; hit.p = ro + rd * t; hit.n = vec3(-1.0, 0.0, 0.0); hit.mat = RD_MAT_RIGHT;
        }
    }

    {
        float st;
        vec3 sn;
        if (rdIntersectSphere(ro, rd, RD_MIRROR_CENTER, RD_MIRROR_RADIUS, hit.t, st, sn)) {
            hit.t = st; hit.p = ro + rd * st; hit.n = sn; hit.mat = RD_MAT_MIRROR;
        }
        if (rdIntersectSphere(ro, rd, RD_GLASS_CENTER, RD_GLASS_RADIUS, hit.t, st, sn)) {
            hit.t = st; hit.p = ro + rd * st; hit.n = sn; hit.mat = RD_MAT_GLASS;
        }
    }
    return hit.mat >= 0;
}

vec2 rdRoomUv(int mat, vec3 p) {
    if (mat == RD_MAT_FLOOR) {
        return vec2(p.x * 0.30 + 0.13, p.z * 0.30 + 0.27);
    }
    if (mat == RD_MAT_CEIL) {
        return vec2(p.x * 0.24 + 0.40, p.z * 0.24);
    }
    if (mat == RD_MAT_BACK) {
        return vec2(p.x * 0.28 + 0.50, p.y * 0.28 + 0.10);
    }
    if (mat == RD_MAT_FRONT) {
        return vec2(p.x * 0.28 + 0.20, p.y * 0.28 + 0.30);
    }
    if (mat == RD_MAT_LEFT) {
        return vec2(p.z * 0.28 + 0.30, p.y * 0.28 + 0.20);
    }
    if (mat == RD_MAT_RIGHT) {
        return vec2(p.z * 0.28 + 0.70, p.y * 0.28 + 0.15);
    }
    return vec2(0.0);
}

// Surface point differentials from tangent-plane intersection:
// dp = dO + t*dD - d * (n.(dO + t*dD)) / (n.d)
vec3 rdSurfaceDiff(vec3 dO, vec3 dD, vec3 d, float t, vec3 n) {
    vec3 a = dO + t * dD;
    float denom = dot(n, d);
    if (abs(denom) < 1.0e-5) {
        return a;
    }
    return a - d * (dot(n, a) / denom);
}

vec3 rdSphereNormalDiff(vec3 dp, vec3 nOut, float radius) {
    return (dp - nOut * dot(nOut, dp)) / radius;
}

float rdFresnelDielectric(float cosI, float etaI, float etaT) {
    float sinT = (etaI / etaT) * sqrt(max(0.0, 1.0 - cosI * cosI));
    if (sinT >= 1.0) {
        return 1.0;
    }
    float cosT = sqrt(max(0.0, 1.0 - sinT * sinT));
    float rs = (etaI * cosI - etaT * cosT) / max(etaI * cosI + etaT * cosT, 1.0e-5);
    float rp = (etaT * cosI - etaI * cosT) / max(etaT * cosI + etaI * cosT, 1.0e-5);
    return clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
}

vec3 rdHeatColor(float lod) {
    float t = clamp((lod + 1.0) / 7.5, 0.0, 1.0);
    vec3 c0 = vec3(0.04, 0.12, 0.75);
    vec3 c1 = vec3(0.04, 0.72, 0.34);
    vec3 c2 = vec3(0.95, 0.80, 0.12);
    vec3 c3 = vec3(0.95, 0.14, 0.06);
    if (t < 0.33) {
        return mix(c0, c1, t / 0.33);
    }
    if (t < 0.66) {
        return mix(c1, c2, (t - 0.33) / 0.33);
    }
    return mix(c2, c3, (t - 0.66) / 0.34);
}

// Filtered texture lookup function (PBRT Ch.10 style anisotropic footprint).
// duvdx/duvdy are UV derivatives from ray differentials. The footprint ellipse
// is approximated by its major/minor UV-gradient vectors:
//   * minor axis -> mip LOD (hardware trilinear pre-filter across the narrow axis)
//   * major axis -> up to 8 Gaussian-weighted taps along the elongated axis
// Eccentricity is clamped to 8:1 by increasing the LOD when needed, keeping the
// footprint fully covered (standard anisotropic filtering). Compared with
// isotropic textureGrad (which picks LOD from the major axis), this preserves
// sharp detail along grazing / refracted / reflected stretching directions.
vec3 rdFilteredTexture(vec2 uv, vec2 duvdx, vec2 duvdy) {
    const float texSize = RD_TEX_SIZE;
    vec2 d0 = duvdx * texSize;
    vec2 d1 = duvdy * texSize;
    float l0 = length(d0);
    float l1 = length(d1);
    if (l0 < l1) {
        vec2 td = d0; d0 = d1; d1 = td;
        float tl = l0; l0 = l1; l1 = tl;
    }
    float majorLen = max(l0, 1.0e-4);
    float minorLen = max(l1, 1.0e-4);

    // Magnified footprint: one bilinear base-level tap is exact.
    if (majorLen <= 1.25) {
        return textureLod(uTexture, uv, 0.0).rgb;
    }

    const float kMaxAniso = 8.0;
    float minorEff = max(minorLen, majorLen / kMaxAniso);
    float lod = clamp(log2(max(minorEff, 1.0)), 0.0, 9.0);
    float ratio = clamp(majorLen / max(minorEff, 1.0e-4), 1.0, kMaxAniso);
    int taps = int(clamp(ceil(ratio), 1.0, kMaxAniso));
    if (taps <= 1) {
        return textureLod(uTexture, uv, lod).rgb;
    }

    vec2 majorDir = d0 / majorLen;
    float spanUV = majorLen / texSize;
    vec3 acc = vec3(0.0);
    float weightSum = 0.0;
    for (int i = 0; i < 8; ++i) {
        if (i >= taps) {
            break;
        }
        float t = (float(i) + 0.5) / float(taps) - 0.5;  // [-0.5, 0.5]
        float u = t * 2.0;                                // [-1, 1]
        float w = exp(-2.0 * u * u);                      // Gaussian EWA-like kernel
        vec2 off = majorDir * (spanUV * t);
        acc += w * textureLod(uTexture, uv + off, lod).rgb;
        weightSum += w;
    }
    return acc / max(weightSum, 1.0e-5);
}

vec3 rdSamplePatternTexture(int mode, vec2 uv, vec2 duvdx, vec2 duvdy) {
    if (mode == 1) {
        // No ray differentials: constant base level -> aliasing on minified
        // reflections / refractions and distant walls.
        return textureLod(uTexture, uv, 0.0).rgb;
    }
    if (mode == 3) {
        return rdFilteredTexture(uv, duvdx, duvdy);
    }
    // PBRT ray-differential footprint -> hardware mip selection.
    return textureGrad(uTexture, uv, duvdx, duvdy).rgb;
}

// Sample the pattern texture with the selected filter function, then apply
// deterministic gallery shading.
vec3 rdShadeRoom(vec3 p, vec3 n, int mat, vec3 dpx, vec3 dpy, int mode) {
    if (mat == RD_MAT_PANEL) {
        return (mode == 2) ? vec3(1.0, 0.85, 0.3) : RD_PANEL_EMISSION;
    }

    vec2 uv = rdRoomUv(mat, p);
    vec2 uvx = rdRoomUv(mat, p + dpx);
    vec2 uvy = rdRoomUv(mat, p + dpy);
    vec2 duvdx = uvx - uv;
    vec2 duvdy = uvy - uv;

    if (mode == 2) {
        float gx = length(duvdx * RD_TEX_SIZE);
        float gy = length(duvdy * RD_TEX_SIZE);
        float lod = log2(max(max(gx, gy), 1.0e-4));
        vec3 heat = rdHeatColor(lod);
        float ndl = max(dot(n, RD_LIGHT_DIR), 0.0);
        return mix(heat, heat * (0.45 + 0.55 * ndl), 0.45);
    }

    vec3 tex = rdSamplePatternTexture(mode, uv, duvdx, duvdy);

    float ndl = max(dot(n, RD_LIGHT_DIR), 0.0);
    float shade = 0.44 + 0.64 * ndl;
    vec3 tint = vec3(1.0);
    if (mat == RD_MAT_BACK) {
        tint = vec3(1.0, 0.96, 0.90);
    } else if (mat == RD_MAT_FLOOR) {
        tint = vec3(0.90, 0.92, 0.96);
    } else if (mat == RD_MAT_CEIL) {
        shade *= 0.62;
        tint = vec3(0.56, 0.60, 0.68);
    } else if (mat == RD_MAT_LEFT) {
        tint = vec3(1.0, 0.92, 0.88);
    } else if (mat == RD_MAT_RIGHT) {
        tint = vec3(0.88, 0.96, 1.0);
    }
    vec3 col = tex * tint * shade;

    if (mat == RD_MAT_FLOOR) {
        // Soft contact AO puddles under the two spheres.
        float d1 = length(p.xz - RD_MIRROR_CENTER.xz);
        float d2 = length(p.xz - RD_GLASS_CENTER.xz);
        float a1 = 1.0 - smoothstep(RD_MIRROR_RADIUS * 0.55, RD_MIRROR_RADIUS * 1.85, d1);
        float a2 = 1.0 - smoothstep(RD_GLASS_RADIUS * 0.55, RD_GLASS_RADIUS * 1.85, d2);
        col *= 1.0 - 0.38 * max(a1, a2);
    }
    return col;
}

vec3 rdTrace(RdRay primary, int mode) {
    vec3 sO[RD_STACK];
    vec3 sD[RD_STACK];
    vec3 sXO[RD_STACK];
    vec3 sXD[RD_STACK];
    vec3 sYO[RD_STACK];
    vec3 sYD[RD_STACK];
    vec3 sW[RD_STACK];
    int sDepth[RD_STACK];

    int top = 0;
    sO[top] = primary.o; sD[top] = primary.d;
    sXO[top] = primary.dxO; sXD[top] = primary.dxD;
    sYO[top] = primary.dyO; sYD[top] = primary.dyD;
    sW[top] = vec3(1.0); sDepth[top] = 0;
    ++top;

    vec3 radiance = vec3(0.0);
    const float eps = 1.0e-3;

    for (int step = 0; step < RD_MAX_STEPS; ++step) {
        if (top <= 0) {
            break;
        }
        --top;
        vec3 o = sO[top];
        vec3 d = sD[top];
        vec3 dxO = sXO[top];
        vec3 dxD = sXD[top];
        vec3 dyO = sYO[top];
        vec3 dyD = sYD[top];
        vec3 weight = sW[top];
        int depth = sDepth[top];

        if (max(weight.r, max(weight.g, weight.b)) < 2.0e-3) {
            continue;
        }

        RdHit hit;
        if (!rdIntersect(o, d, hit)) {
            continue;
        }

        if (hit.mat == RD_MAT_PANEL) {
            radiance += weight * ((mode == 2) ? vec3(1.0, 0.85, 0.3) : RD_PANEL_EMISSION);
            continue;
        }

        if (hit.mat == RD_MAT_MIRROR) {
            if (depth >= RD_MAX_DEPTH) {
                continue;
            }
            vec3 dpx = rdSurfaceDiff(dxO, dxD, d, hit.t, hit.n);
            vec3 dpy = rdSurfaceDiff(dyO, dyD, d, hit.t, hit.n);
            vec3 nOut = normalize(hit.n);
            vec3 dnx = rdSphereNormalDiff(dpx, nOut, RD_MIRROR_RADIUS);
            vec3 dny = rdSphereNormalDiff(dpy, nOut, RD_MIRROR_RADIUS);

            // Specular reflection and its ray-differential direction.
            vec3 R = reflect(d, nOut);
            vec3 dRx = dxD - 2.0 * ((dot(dxD, nOut) + dot(d, dnx)) * nOut + dot(d, nOut) * dnx);
            vec3 dRy = dyD - 2.0 * ((dot(dyD, nOut) + dot(d, dny)) * nOut + dot(d, nOut) * dny);

            if (top < RD_STACK) {
                vec3 no = hit.p + R * eps;
                sO[top] = no; sD[top] = R;
                sXO[top] = dpx; sXD[top] = dRx;
                sYO[top] = dpy; sYD[top] = dRy;
                sW[top] = weight * RD_CHROME_F0;
                sDepth[top] = depth + 1;
                ++top;
            }
            continue;
        }

        if (hit.mat == RD_MAT_GLASS) {
            if (depth >= RD_MAX_DEPTH) {
                continue;
            }
            vec3 dpx = rdSurfaceDiff(dxO, dxD, d, hit.t, hit.n);
            vec3 dpy = rdSurfaceDiff(dyO, dyD, d, hit.t, hit.n);
            vec3 nOut = normalize(hit.n);
            vec3 dnOutX = rdSphereNormalDiff(dpx, nOut, RD_GLASS_RADIUS);
            vec3 dnOutY = rdSphereNormalDiff(dpy, nOut, RD_GLASS_RADIUS);

            bool front = dot(d, nOut) < 0.0;
            vec3 N = front ? nOut : -nOut;
            vec3 dNx = front ? dnOutX : -dnOutX;
            vec3 dNy = front ? dnOutY : -dnOutY;
            float etaI = front ? 1.0 : RD_GLASS_IOR;
            float etaT = front ? RD_GLASS_IOR : 1.0;
            float eta = etaI / etaT;
            float c = dot(N, d);                      // negative (N faces incident side)
            float cosI = clamp(-c, 0.0, 1.0);
            float F = rdFresnelDielectric(cosI, etaI, etaT);

            // Reflection branch (Fresnel weighted).
            if (F > 1.0e-3 && top < RD_STACK) {
                vec3 R = reflect(d, N);
                vec3 dRx = dxD - 2.0 * ((dot(dxD, N) + dot(d, dNx)) * N + dot(d, N) * dNx);
                vec3 dRy = dyD - 2.0 * ((dot(dyD, N) + dot(d, dNy)) * N + dot(d, N) * dNy);
                sO[top] = hit.p + R * eps; sD[top] = R;
                sXO[top] = dpx; sXD[top] = dRx;
                sYO[top] = dpy; sYD[top] = dRy;
                sW[top] = weight * F;
                sDepth[top] = depth + 1;
                ++top;
            }

            // Transmission branch (Snell refraction + differential).
            float k = 1.0 - eta * eta * (1.0 - c * c);
            if (k > 1.0e-5 && (1.0 - F) > 1.0e-3 && top < RD_STACK) {
                float ct = sqrt(k);
                vec3 T = normalize(eta * d - (eta * c + ct) * N);

                float dcX = dot(dNx, d) + dot(N, dxD);
                float dcY = dot(dNy, d) + dot(N, dyD);
                float dctX = eta * eta * c * dcX / max(ct, 1.0e-4);
                float dctY = eta * eta * c * dcY / max(ct, 1.0e-4);
                vec3 dTx = eta * dxD - (eta * dcX + dctX) * N - (eta * c + ct) * dNx;
                vec3 dTy = eta * dyD - (eta * dcY + dctY) * N - (eta * c + ct) * dNy;

                sO[top] = hit.p + T * eps; sD[top] = T;
                sXO[top] = dpx; sXD[top] = dTx;
                sYO[top] = dpy; sYD[top] = dTy;
                sW[top] = weight * (1.0 - F) * RD_GLASS_TINT;
                sDepth[top] = depth + 1;
                ++top;
            }
            continue;
        }

        // Textured room surface.
        vec3 dpx = rdSurfaceDiff(dxO, dxD, d, hit.t, hit.n);
        vec3 dpy = rdSurfaceDiff(dyO, dyD, d, hit.t, hit.n);
        radiance += weight * rdShadeRoom(hit.p, normalize(hit.n), hit.mat, dpx, dpy, mode);
    }
    return radiance;
}

vec3 raydiffShadeScene() {
    vec2 uv = clamp(vUV, vec2(0.0), vec2(1.0));
    int mode = int(clamp(pc.specular + 0.5, 0.0, 3.0));
    bool needsDifferentials = (mode != 1);

    vec4 world = scene.inverseViewProj * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    vec3 ro = scene.cameraPosition.xyz;
    vec3 rd = normalize(world.xyz / world.w - ro);

    RdRay primary;
    primary.o = ro;
    primary.d = rd;
    primary.dxO = vec3(0.0);
    primary.dyO = vec3(0.0);
    primary.dxD = vec3(0.0);
    primary.dyD = vec3(0.0);

    if (needsDifferentials) {
        // Neighboring pixel rays from screen-space derivatives of the primary
        // UV (pixel-stepping equivalents of PBRT camera differentials).
        vec2 duvdx = dFdx(uv);
        vec2 duvdy = dFdy(uv);
        vec4 wx = scene.inverseViewProj * vec4((uv + duvdx) * 2.0 - 1.0, 1.0, 1.0);
        vec4 wy = scene.inverseViewProj * vec4((uv + duvdy) * 2.0 - 1.0, 1.0, 1.0);
        vec3 rdx = normalize(wx.xyz / wx.w - ro);
        vec3 rdy = normalize(wy.xyz / wy.w - ro);
        primary.dxD = rdx - rd;
        primary.dyD = rdy - rd;
    }

    return rdTrace(primary, mode);
}
