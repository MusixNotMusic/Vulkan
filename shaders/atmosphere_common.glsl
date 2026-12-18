// Shared physically-based Earth atmosphere model for the RDR2 cloud sky.
//
// Implements the model and LUT parameterisations of "A Scalable and Production
// Ready Sky and Atmosphere Rendering Technique" (S. Hillaire, EGSR 2020):
//   * Rayleigh scattering  (5.802, 13.558, 33.1)e-6 1/m, scale height 8 km
//   * Mie scattering/absorption 3.996e-6 + 4.40e-6 1/m, scale height 1.2 km, g=0.8
//   * Ozone absorption (0.650, 1.881, 0.085)e-6 1/m, tent 25 km +- 15 km
//   * Transmittance LUT 256x64 (Bruneton 2017 parameterisation)
//   * Multiple-scattering LUT 32x32 storing Psi_ms (Eqs. 5-10)
//
// Both LUTs live in the static RGBA16F atlas `atmosphere_lut.h2d` (512x64):
//   transmittance : texel offset (0, 0),   size (256, 64)
//   multi-scatter : texel offset (256, 0), size (32, 32)

const float PI = 3.14159265359;
const float ATMO_RG = 6360000.0;             // planet radius (m)
const float ATMO_RT = 6460000.0;             // top of atmosphere (m)
const float ATMO_HEIGHT = 100000.0;          // atmosphere thickness (m)
const vec3 BETA_RAYLEIGH = vec3(5.802, 13.558, 33.1) * 1.0e-6;
const float BETA_MIE_SCAT = 3.996e-6;
const float BETA_MIE_ABS = 4.40e-6;
const float BETA_MIE_EXT = BETA_MIE_SCAT + BETA_MIE_ABS;
const vec3 BETA_OZONE = vec3(0.650, 1.881, 0.085) * 1.0e-6;
const float ATMO_H_RAYLEIGH = 8000.0;
const float ATMO_H_MIE = 1200.0;
const float ATMO_MIE_G = 0.8;
const float ATMO_SUN_ILLUMINANCE = 12.5;

const vec2 ATMO_ATLAS_SIZE = vec2(512.0, 64.0);
const vec2 ATMO_TRANS_OFFSET = vec2(0.0, 0.0);
const vec2 ATMO_TRANS_SIZE = vec2(256.0, 64.0);
const vec2 ATMO_MS_OFFSET = vec2(256.0, 0.0);
const vec2 ATMO_MS_SIZE = vec2(32.0, 32.0);

// Rayleigh phase: 3/(16 pi) * (1 + cos^2).
float phaseRayleigh(float cosTheta) {
    return 3.0 / (16.0 * PI) * (1.0 + cosTheta * cosTheta);
}

// Cornette-Shanks Mie phase (paper Section 4, g = 0.8).
float phaseMie(float cosTheta, float g) {
    float g2 = g * g;
    float k = 3.0 / (8.0 * PI) * (1.0 - g2) / (2.0 + g2);
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1.0e-4);
    return k * (1.0 + cosTheta * cosTheta) / pow(denom, 1.5);
}

// Exponential / ozone-tent medium coefficients at altitude (m).
void atmosphereMedium(float altitude, out vec3 sigmaRay, out float sigmaMieScat, out vec3 sigmaScat,
                      out vec3 sigmaExt) {
    float h = max(altitude, 0.0);
    float dRay = exp(-h / ATMO_H_RAYLEIGH);
    float dMie = exp(-h / ATMO_H_MIE);
    float dOzo = max(0.0, 1.0 - abs(h - 25000.0) / 15000.0);
    sigmaRay = BETA_RAYLEIGH * dRay;
    sigmaMieScat = BETA_MIE_SCAT * dMie;
    sigmaScat = sigmaRay + vec3(sigmaMieScat);
    sigmaExt = sigmaRay + vec3(BETA_MIE_EXT * dMie) + BETA_OZONE * dOzo;
}

vec3 atmosphereExtinction(float altitude) {
    vec3 ray;
    float mie;
    vec3 scat;
    vec3 ext;
    atmosphereMedium(altitude, ray, mie, scat, ext);
    return ext;
}

// Map a (u, v) coordinate inside a LUT region to atlas texture coordinates,
// clamping half a texel inside the region so bilinear taps never bleed into
// neighbouring regions.
vec2 atmosphereAtlasUv(vec2 uv, vec2 offset, vec2 size) {
    vec2 padded = clamp(uv, vec2(0.5) / size, vec2(1.0) - vec2(0.5) / size);
    return (offset + padded * size) / ATMO_ATLAS_SIZE;
}

vec4 atmosphereSampleRegion(sampler2D atmoLut, vec2 uv, vec2 offset, vec2 size) {
    return textureLod(atmoLut, atmosphereAtlasUv(uv, offset, size), 0.0);
}

// Bruneton 2017 transmittance LUT parameterisation: (radius, cos zenith) ->
// LUT uv.  radius is distance from planet center (m), mu = cos(view zenith).
vec2 transmittanceLutUv(float radius, float mu) {
    float H = sqrt(ATMO_RT * ATMO_RT - ATMO_RG * ATMO_RG);
    float rho = sqrt(max((radius - ATMO_RG) * (radius + ATMO_RG), 0.0));
    float disc = radius * radius * (mu * mu - 1.0) + ATMO_RT * ATMO_RT;
    float d = max(0.0, -radius * mu + sqrt(max(disc, 0.0)));
    float dMin = ATMO_RT - radius;
    float dMax = rho + H;
    float xMu = (d - dMin) / max(dMax - dMin, 1.0e-3);
    float xR = rho / H;
    return vec2(xMu, xR);
}

vec3 sampleTransmittanceLut(sampler2D atmoLut, float radius, float mu) {
    vec2 uv = transmittanceLutUv(radius, mu);
    return atmosphereSampleRegion(atmoLut, uv, ATMO_TRANS_OFFSET, ATMO_TRANS_SIZE).rgb;
}

// Sun transmittance from a camera-relative position `rel` (world offset from
// the camera, +Y local up) toward `sunDir`.  Includes the planet shadow test.
vec3 sunTransmittanceAtRel(sampler2D atmoLut, vec3 rel, float camAlt, vec3 sunDir) {
    vec3 p = vec3(rel.x, ATMO_RG + camAlt + rel.y, rel.z);
    float r = length(p);
    float alt = max(r - ATMO_RG, 0.0);
    float mu = dot(p, sunDir) / max(r, 1.0);
    // Accurate r^2 - RG^2 without catastrophic cancellation.
    float rr = alt * (2.0 * ATMO_RG + alt);
    float b = r * mu;
    float disc = b * b - rr;
    if (mu < 0.0 && disc >= 0.0) {
        return vec3(0.0);
    }
    return sampleTransmittanceLut(atmoLut, r, clamp(mu, -1.0, 1.0));
}

// Psi_ms lookup: u = 0.5 + 0.5 * cos(sun zenith), v = altitude / 100 km.
vec3 sampleMultiScatterLut(sampler2D atmoLut, float altitude, float sunMu) {
    vec2 uv = vec2(0.5 + 0.5 * clamp(sunMu, -1.0, 1.0), clamp(altitude / ATMO_HEIGHT, 0.0, 1.0));
    return atmosphereSampleRegion(atmoLut, uv, ATMO_MS_OFFSET, ATMO_MS_SIZE).rgb;
}

// Sky-View LUT parameterisation: nonlinear latitude mapping concentrates
// texels near the horizon; longitude covers the full 360 degrees around +Y.
vec2 skyViewLutUv(vec3 rd) {
    float lat = asin(clamp(rd.y, -1.0, 1.0));
    float latN = lat / (0.5 * PI);
    float v = 0.5 + 0.5 * sign(latN) * sqrt(abs(latN));
    float lon = atan(rd.x, rd.z) / (2.0 * PI) + 0.5;
    return vec2(lon, v);
}

// Inverse of skyViewLutUv (generation shader).
vec3 skyViewLutDirection(vec2 uv) {
    float s = clamp(uv.y * 2.0 - 1.0, -1.0, 1.0);
    float lat = sign(s) * (0.5 * PI) * s * s;
    float lon = (uv.x - 0.5) * 2.0 * PI;
    float cl = cos(lat);
    return vec3(sin(lon) * cl, sin(lat), cos(lon) * cl);
}
