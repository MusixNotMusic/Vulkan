#version 460

// Dynamic Sky-View LUT (Hillaire 2020, Section 5.3): integrates the physical
// atmosphere along each view direction from the current camera altitude and
// sun direction into a 192x108 RGBA16F latitude/longitude table.
//
// Output:
//   rgb = in-scattered sky radiance (for unit sun illuminance; no sun disk)
//   a   = transmittance to the end of the ray (ground if hit, else top)

#include "atmosphere_common.glsl"

layout(location = 0) in vec2 vNdc;

layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProj;
    mat4 inverseViewProj;
    vec4 cameraPosition;
    vec4 lightPosition;
} scene;

layout(set = 0, binding = 3) uniform sampler2D uAtmoLut;

layout(location = 0) out vec4 outColor;

const int SKY_VIEW_STEPS = 32;

void main() {
    vec2 uv = vNdc * 0.5 + 0.5;
    vec3 rd = skyViewLutDirection(uv);

    vec3 ro = scene.cameraPosition.xyz;
    vec3 sunDir = normalize(scene.lightPosition.xyz - ro);
    float camAlt = max(ro.y, 0.0);
    float r0 = ATMO_RG + camAlt;
    float r0sq = r0 * r0;

    // Ray/sphere intersections from the camera radius r0 along local RD.
    float b = r0 * rd.y;
    float cTop = r0sq - ATMO_RT * ATMO_RT;
    float tTop = -b + sqrt(max(b * b - cTop, 0.0));
    float cGround = (r0 - ATMO_RG) * (r0 + ATMO_RG);
    float discGround = b * b - cGround;
    float tGround = -1.0;
    if (b < 0.0 && discGround >= 0.0) {
        tGround = -b - sqrt(discGround);
    }
    bool hitsGround = (tGround > 0.0) && (tGround < tTop);
    float tEnd = hitsGround ? tGround : tTop;
    if (tEnd <= 0.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float cosTheta = dot(rd, sunDir);
    float phaseR = phaseRayleigh(cosTheta);
    float phaseM = phaseMie(cosTheta, ATMO_MIE_G);

    vec3 luminance = vec3(0.0);
    vec3 transmittance = vec3(1.0);

    for (int i = 0; i < SKY_VIEW_STEPS; ++i) {
        float u0 = float(i) / float(SKY_VIEW_STEPS);
        float u1 = float(i + 1) / float(SKY_VIEW_STEPS);
        // Quadratic mapping concentrates samples near the camera/dense layers.
        float t0 = tEnd * u0 * u0;
        float t1 = tEnd * u1 * u1;
        float dt = t1 - t0;
        float tm = 0.5 * (t0 + t1);

        float r2 = r0sq + 2.0 * r0 * rd.y * tm + tm * tm;
        float r = sqrt(max(r2, 1.0));
        float alt = max(r - ATMO_RG, 0.0);

        vec3 sigmaRay;
        float sigmaMie;
        vec3 sigmaScat;
        vec3 sigmaExt;
        atmosphereMedium(alt, sigmaRay, sigmaMie, sigmaScat, sigmaExt);

        vec3 p = vec3(rd.x * tm, r0 + rd.y * tm, rd.z * tm);
        float sunMu = dot(p, sunDir) / r;

        // Sun transmittance (with planet shadow) at the sample altitude.
        float rr = alt * (2.0 * ATMO_RG + alt);
        float sb = r * sunMu;
        float sunDisc = sb * sb - rr;
        vec3 sunT = vec3(0.0);
        if (!(sunMu < 0.0 && sunDisc >= 0.0)) {
            sunT = sampleTransmittanceLut(uAtmoLut, r, clamp(sunMu, -1.0, 1.0));
        }

        // Isotropic multiple scattering (paper Eq. 11 Psi_ms term).
        vec3 psi = sampleMultiScatterLut(uAtmoLut, alt, sunMu);

        vec3 source = (sigmaRay * phaseR + vec3(sigmaMie) * phaseM) * sunT + sigmaScat * psi;

        vec3 stepT = exp(-sigmaExt * dt);
        vec3 integrated = (vec3(1.0) - stepT) / max(sigmaExt, vec3(1.0e-12));
        luminance += transmittance * source * integrated;
        transmittance *= stepT;
        if (max(transmittance.r, max(transmittance.g, transmittance.b)) < 1.0e-4) {
            break;
        }
    }

    float transAvg = dot(transmittance, vec3(1.0 / 3.0));
    outColor = vec4(luminance, transAvg);
}
