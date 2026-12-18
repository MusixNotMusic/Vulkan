#include "WeatherSimulation.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int N = WeatherSimulation::kGridSize;

float clampf(float v, float lo, float hi) {
    return std::min(std::max(v, lo), hi);
}

float smoothStep(float edge0, float edge1, float x) {
    const float t = clampf((x - edge0) / std::max(edge1 - edge0, 1.0e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float wrapUnit(float v) {
    v -= std::floor(v);
    return v;
}

// Small deterministic RNG (xorshift32) so each preset/seed is reproducible.
struct Rng {
    uint32_t state = 0x9E3779B9u;
    explicit Rng(uint32_t seed) : state(seed == 0 ? 0x1234567u : seed) {}
    uint32_t next() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }
    float uniform() {
        return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f);
    }
    float range(float lo, float hi) {
        return lo + (hi - lo) * uniform();
    }
};

}  // namespace

WeatherSimulation::WeatherSimulation() {
    reset(Regime::Cumulus, 1337u);
}

WeatherSimulation::Params WeatherSimulation::paramsFor(Regime regime) {
    Params p;
    switch (regime) {
        case Regime::Stratus:
            p.baseU0 = 0.0012f;
            p.baseV0 = 0.0002f;
            p.baseU1 = 0.0008f;
            p.baseV1 = 0.0014f;
            p.geoGain0 = 0.040f;
            p.inflowGain0 = 0.028f;
            p.geoGain1 = 0.040f;
            p.inflowGain1 = 0.008f;
            p.windRelax0 = 0.15f;
            p.windRelax1 = 0.08f;
            p.pressureDamp = 0.008f;
            p.pressureFeedback = 0.025f;
            p.upperPressureFeedback = 0.01f;
            p.satLow = 0.34f;
            p.satHigh = 0.50f;
            p.condRateLow = 0.22f;
            p.condRateHigh = 0.18f;
            p.evapRate = 0.012f;
            p.rainRate = 0.004f;
            p.fluxRate = 0.04f;
            p.sourceRate = 0.0030f;
            p.sourceRadiusMin = 0.050f;
            p.sourceRadiusMax = 0.080f;
            p.sourceHumidity = 0.70f;
            p.backgroundHumidity = 0.07f;
            p.upperInitial = 0.015f;
            p.upperBackground = 0.020f;
            p.pressureSeed = 0.18f;
            p.convScale = 30.0f;
            p.pressureLiftScale = 0.30f;
            p.liftSatReduction = 0.22f;
            p.typeBase = 0.10f;
            p.typeBoost = 0.10f;
            p.shearBase = 0.18f;
            p.shearGain = 0.35f;
            p.shearRef = 0.04f;
            p.sourceCount = 10;
            break;

        case Regime::Congestus:
            p.baseU0 = 0.0016f;
            p.baseV0 = 0.0005f;
            p.baseU1 = -0.0022f;
            p.baseV1 = 0.0048f;
            p.geoGain0 = 0.062f;
            p.inflowGain0 = 0.042f;
            p.geoGain1 = 0.060f;
            p.inflowGain1 = 0.012f;
            p.windRelax0 = 0.19f;
            p.windRelax1 = 0.09f;
            p.pressureDamp = 0.006f;
            p.pressureFeedback = 0.085f;
            p.upperPressureFeedback = 0.045f;
            p.satLow = 0.42f;
            p.satHigh = 0.48f;
            p.condRateLow = 0.34f;
            p.condRateHigh = 0.24f;
            p.evapRate = 0.015f;
            p.rainRate = 0.007f;
            p.fluxRate = 0.55f;
            p.sourceRate = 0.0032f;
            p.sourceRadiusMin = 0.044f;
            p.sourceRadiusMax = 0.070f;
            p.sourceHumidity = 0.88f;
            p.backgroundHumidity = 0.09f;
            p.upperInitial = 0.08f;
            p.upperBackground = 0.040f;
            p.pressureSeed = 0.42f;
            p.convScale = 48.0f;
            p.pressureLiftScale = 0.50f;
            p.liftSatReduction = 0.36f;
            p.typeBase = 0.58f;
            p.typeBoost = 0.16f;
            p.shearBase = 0.36f;
            p.shearGain = 0.60f;
            p.shearRef = 0.055f;
            p.sourceCount = 9;
            break;

        case Regime::Cumulonimbus:
            p.baseU0 = 0.0015f;
            p.baseV0 = 0.0008f;
            p.baseU1 = -0.0035f;
            p.baseV1 = 0.0075f;
            p.geoGain0 = 0.072f;
            p.inflowGain0 = 0.048f;
            p.geoGain1 = 0.065f;
            p.inflowGain1 = 0.012f;
            p.windRelax0 = 0.20f;
            p.windRelax1 = 0.10f;
            p.pressureDamp = 0.005f;
            p.pressureFeedback = 0.10f;
            p.upperPressureFeedback = 0.08f;
            p.satLow = 0.40f;
            p.satHigh = 0.46f;
            p.condRateLow = 0.38f;
            p.condRateHigh = 0.27f;
            p.evapRate = 0.014f;
            p.rainRate = 0.009f;
            p.fluxRate = 1.0f;
            p.sourceRate = 0.0040f;
            p.sourceRadiusMin = 0.050f;
            p.sourceRadiusMax = 0.082f;
            p.sourceHumidity = 0.95f;
            p.backgroundHumidity = 0.08f;
            p.upperInitial = 0.16f;
            p.upperBackground = 0.045f;
            p.pressureSeed = 0.55f;
            p.convScale = 52.0f;
            p.pressureLiftScale = 0.55f;
            p.liftSatReduction = 0.38f;
            p.typeBase = 0.78f;
            p.typeBoost = 0.18f;
            p.shearBase = 0.50f;
            p.shearGain = 0.65f;
            p.shearRef = 0.06f;
            p.sourceCount = 8;
            break;

        case Regime::Cumulus:
        default:
            p.baseU0 = 0.0018f;
            p.baseV0 = 0.0005f;
            p.baseU1 = -0.0012f;
            p.baseV1 = 0.0034f;
            p.geoGain0 = 0.058f;
            p.inflowGain0 = 0.040f;
            p.geoGain1 = 0.055f;
            p.inflowGain1 = 0.010f;
            p.windRelax0 = 0.18f;
            p.windRelax1 = 0.09f;
            p.pressureDamp = 0.006f;
            p.pressureFeedback = 0.055f;
            p.upperPressureFeedback = 0.030f;
            p.satLow = 0.40f;
            p.satHigh = 0.48f;
            p.condRateLow = 0.30f;
            p.condRateHigh = 0.22f;
            p.evapRate = 0.018f;
            p.rainRate = 0.006f;
            p.fluxRate = 0.25f;
            p.sourceRate = 0.0028f;
            p.sourceRadiusMin = 0.042f;
            p.sourceRadiusMax = 0.066f;
            p.sourceHumidity = 0.82f;
            p.backgroundHumidity = 0.09f;
            p.upperInitial = 0.04f;
            p.upperBackground = 0.035f;
            p.pressureSeed = 0.32f;
            p.convScale = 42.0f;
            p.pressureLiftScale = 0.45f;
            p.liftSatReduction = 0.32f;
            p.typeBase = 0.44f;
            p.typeBoost = 0.18f;
            p.shearBase = 0.28f;
            p.shearGain = 0.65f;
            p.shearRef = 0.05f;
            p.sourceCount = 10;
            break;
    }
    return p;
}

float WeatherSimulation::samplePeriodic(const std::vector<float>& field, float x, float y) const {
    // Floor-based wrap keeps coordinates in [0, N). Explicit guards handle
    // rounding to exactly N near the periodic seam (float subtraction can
    // round -epsilon + N up to N), which would otherwise index one past a row.
    x -= std::floor(x / static_cast<float>(N)) * static_cast<float>(N);
    y -= std::floor(y / static_cast<float>(N)) * static_cast<float>(N);
    if (!(x >= 0.0f && x < static_cast<float>(N))) {
        x = 0.0f;
    }
    if (!(y >= 0.0f && y < static_cast<float>(N))) {
        y = 0.0f;
    }
    const int x0 = std::min(static_cast<int>(x), N - 1);
    const int y0 = std::min(static_cast<int>(y), N - 1);
    const float fx = clampf(x - static_cast<float>(x0), 0.0f, 1.0f);
    const float fy = clampf(y - static_cast<float>(y0), 0.0f, 1.0f);
    const int x1 = (x0 + 1) % N;
    const int y1 = (y0 + 1) % N;
    const float v00 = field[y0 * N + x0];
    const float v10 = field[y0 * N + x1];
    const float v01 = field[y1 * N + x0];
    const float v11 = field[y1 * N + x1];
    return (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) + (v01 * (1.0f - fx) + v11 * fx) * fy;
}

void WeatherSimulation::advect(std::vector<float>& field, const std::vector<float>& u,
                               const std::vector<float>& v) {
    tmp_.resize(static_cast<size_t>(N) * N);
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const int i = y * N + x;
            tmp_[i] = samplePeriodic(field, static_cast<float>(x) - u[i], static_cast<float>(y) - v[i]);
        }
    }
    field.swap(tmp_);
}

void WeatherSimulation::diffuse(std::vector<float>& field, float amount) {
    tmp_.resize(static_cast<size_t>(N) * N);
    for (int y = 0; y < N; ++y) {
        const int ym = (y + N - 1) % N;
        const int yp = (y + 1) % N;
        for (int x = 0; x < N; ++x) {
            const int xm = (x + N - 1) % N;
            const int xp = (x + 1) % N;
            const float c = field[y * N + x];
            const float lap = field[y * N + xp] + field[y * N + xm] + field[yp * N + x] + field[ym * N + x] -
                              4.0f * c;
            tmp_[y * N + x] = c + amount * lap;
        }
    }
    field.swap(tmp_);
}

void WeatherSimulation::reset(Regime regime, uint32_t seed) {
    regime_ = regime;
    params_ = paramsFor(regime);

    const size_t count = static_cast<size_t>(N) * N;
    p0_.assign(count, 0.0f);
    p1_.assign(count, 0.0f);
    q0_.assign(count, 0.0f);
    q1_.assign(count, 0.0f);
    c0_.assign(count, 0.0f);
    c1_.assign(count, 0.0f);
    w0_.assign(count, 0.0f);
    w1_.assign(count, 0.0f);
    u0_.assign(count, params_.baseU0);
    v0_.assign(count, params_.baseV0);
    u1_.assign(count, params_.baseU1);
    v1_.assign(count, params_.baseV1);
    src0_.assign(count, 0.0f);
    src1_.assign(count, 0.0f);
    energy_.assign(count, 0.0f);
    tmp_.assign(count, 0.0f);

    // Sparse localized moisture sources. The first anchors sit in the default
    // camera's forward view; the rest wrap around the 85 km periodic domain so
    // orbiting/flying always finds separated local cloud clusters.
    static constexpr float kAnchors[12][2] = {
        {0.060f, 0.270f}, {0.200f, 0.160f}, {0.330f, 0.340f}, {0.100f, 0.460f},
        {0.550f, 0.620f}, {0.780f, 0.720f}, {0.900f, 0.180f}, {0.680f, 0.940f},
        {0.450f, 0.100f}, {0.520f, 0.850f}, {0.860f, 0.520f}, {0.300f, 0.680f},
    };
    const int seedOffset = static_cast<int>(regime);
    Rng rng(seed * 2654435761u + static_cast<uint32_t>(seedOffset + 1) * 97531u + 0x51ED270Bu);
    const int sourceCount = std::min(params_.sourceCount, 12);
    for (int s = 0; s < sourceCount; ++s) {
        float cx = 0.0f;
        float cy = 0.0f;
        if (s < 12) {
            cx = kAnchors[s][0] + rng.range(-0.022f, 0.022f);
            cy = kAnchors[s][1] + rng.range(-0.022f, 0.022f);
        } else {
            cx = rng.uniform();
            cy = rng.uniform();
        }
        cx = wrapUnit(cx);
        cy = wrapUnit(cy);
        const float sigma = rng.range(params_.sourceRadiusMin, params_.sourceRadiusMax);
        const float amp = rng.range(0.85f, 1.10f);
        const float invTwoSigma2 = 1.0f / (2.0f * sigma * sigma);
        const int reach = std::min(N / 2, static_cast<int>(std::ceil(sigma * 3.0f * N)));
        const int icx = static_cast<int>(cx * N);
        const int icy = static_cast<int>(cy * N);
        for (int dy = -reach; dy <= reach; ++dy) {
            const int y = ((icy + dy) % N + N) % N;
            const float wy = static_cast<float>(icy + dy) / static_cast<float>(N) - cy;
            for (int dx = -reach; dx <= reach; ++dx) {
                const int x = ((icx + dx) % N + N) % N;
                const float wx = static_cast<float>(icx + dx) / static_cast<float>(N) - cx;
                const float d2 = wx * wx + wy * wy;
                const float w = amp * std::exp(-d2 * invTwoSigma2);
                src0_[y * N + x] = std::min(src0_[y * N + x] + w, 1.25f);
            }
        }
    }

    for (size_t i = 0; i < count; ++i) {
        const float source = clampf(src0_[i], 0.0f, 1.25f);
        q0_[i] = clampf(params_.backgroundHumidity + source * params_.sourceHumidity, 0.0f, 1.25f);
        q1_[i] = clampf(params_.upperBackground + source * params_.upperInitial, 0.0f, 1.25f);
        p0_[i] = -params_.pressureSeed * source;
        p1_[i] = params_.pressureSeed * 0.25f * source;
        src1_[i] = source;
    }

    // Spin up a developed but sparse cloud field before the first frame.
    for (int i = 0; i < 16; ++i) {
        step();
    }
}

void WeatherSimulation::step() {
    // 1. Wind response: base flow + geostrophic circulation + frictional inflow
    //    toward low-pressure anomalies.
    for (int y = 0; y < N; ++y) {
        const int ym = (y + N - 1) % N;
        const int yp = (y + 1) % N;
        for (int x = 0; x < N; ++x) {
            const int xm = (x + N - 1) % N;
            const int xp = (x + 1) % N;
            const int i = y * N + x;
            const float gx0 = 0.5f * (p0_[y * N + xp] - p0_[y * N + xm]);
            const float gy0 = 0.5f * (p0_[yp * N + x] - p0_[ym * N + x]);
            const float gx1 = 0.5f * (p1_[y * N + xp] - p1_[y * N + xm]);
            const float gy1 = 0.5f * (p1_[yp * N + x] - p1_[ym * N + x]);

            const float uT0 = params_.baseU0 + params_.geoGain0 * (-gy0) - params_.inflowGain0 * gx0;
            const float vT0 = params_.baseV0 + params_.geoGain0 * gx0 - params_.inflowGain0 * gy0;
            const float uT1 = params_.baseU1 + params_.geoGain1 * (-gy1) - params_.inflowGain1 * gx1;
            const float vT1 = params_.baseV1 + params_.geoGain1 * gx1 - params_.inflowGain1 * gy1;

            u0_[i] = clampf(u0_[i] + (uT0 - u0_[i]) * params_.windRelax0, -0.22f, 0.22f);
            v0_[i] = clampf(v0_[i] + (vT0 - v0_[i]) * params_.windRelax0, -0.22f, 0.22f);
            u1_[i] = clampf(u1_[i] + (uT1 - u1_[i]) * params_.windRelax1, -0.26f, 0.26f);
            v1_[i] = clampf(v1_[i] + (vT1 - v1_[i]) * params_.windRelax1, -0.26f, 0.26f);
        }
    }

    // 2. Semi-Lagrangian advection by each layer's wind (cells per step).
    advect(p0_, u0_, v0_);
    advect(q0_, u0_, v0_);
    advect(c0_, u0_, v0_);
    advect(w0_, u0_, v0_);
    advect(p1_, u1_, v1_);
    advect(q1_, u1_, v1_);
    advect(c1_, u1_, v1_);
    advect(w1_, u1_, v1_);

    diffuse(p0_, 0.020f);
    diffuse(p1_, 0.020f);
    diffuse(q0_, 0.015f);
    diffuse(q1_, 0.015f);

    // 3. Local thermodynamics: convergence / low pressure -> updraft ->
    //    condensation -> pressure feedback; strong updrafts loft moisture into
    //    the upper layer where shear / anvil cloud water forms.
    for (int y = 0; y < N; ++y) {
        const int ym = (y + N - 1) % N;
        const int yp = (y + 1) % N;
        for (int x = 0; x < N; ++x) {
            const int xm = (x + N - 1) % N;
            const int xp = (x + 1) % N;
            const int i = y * N + x;

            const float div0 = 0.5f * ((u0_[y * N + xp] - u0_[y * N + xm]) +
                                       (v0_[yp * N + x] - v0_[ym * N + x]));
            const float conv0 = std::max(-div0, 0.0f);
            const float lowP0 = std::max(-p0_[i], 0.0f);
            const float updraft = clampf(conv0 * params_.convScale + lowP0 * params_.pressureLiftScale, 0.0f, 1.5f);
            energy_[i] = updraft;

            const float qIn = clampf(q0_[i] + src0_[i] * params_.sourceRate, 0.0f, 1.25f);
            q0_[i] = qIn;
            const float satEff = params_.satLow - updraft * params_.liftSatReduction;
            const float excess = q0_[i] - satEff;
            if (excess > 0.0f) {
                const float cond = std::min(q0_[i], excess * params_.condRateLow *
                                                          (0.65f + 0.55f * std::min(updraft, 1.0f)));
                c0_[i] += cond;
                q0_[i] -= cond;
                p0_[i] -= cond * params_.pressureFeedback;
                if (params_.fluxRate > 0.0f) {
                    const float loft = std::min(c0_[i], cond * params_.fluxRate * (0.4f + std::min(updraft, 1.0f)));
                    c0_[i] -= loft;
                    q1_[i] += loft * 1.10f;
                }
            } else if (c0_[i] > 0.0f) {
                const float evap = c0_[i] * params_.evapRate;
                c0_[i] = std::max(0.0f, c0_[i] - evap);
                q0_[i] += evap * 0.55f;
            }
            const float rain = c0_[i] * params_.rainRate;
            c0_[i] = std::max(0.0f, c0_[i] - rain);
            w0_[i] = clampf(w0_[i] * 0.982f + rain * 6.0f, 0.0f, 1.5f);

            // Upper layer: moisture flux/precip, wind shear and anvil clouds.
            const float div1 = 0.5f * ((u1_[y * N + xp] - u1_[y * N + xm]) +
                                       (v1_[yp * N + x] - v1_[ym * N + x]));
            const float conv1 = std::max(-div1, 0.0f);
            const float lowP1 = std::max(-p1_[i], 0.0f);
            const float updraft1 = clampf(conv1 * params_.convScale * 0.8f +
                                              lowP1 * params_.pressureLiftScale * 0.6f + updraft * 0.25f,
                                          0.0f, 1.5f);
            const float satHighEff = params_.satHigh - updraft1 * params_.liftSatReduction;
            const float excess1 = q1_[i] - satHighEff;
            if (excess1 > 0.0f) {
                const float cond1 = std::min(q1_[i], excess1 * params_.condRateHigh *
                                                             (0.60f + 0.50f * std::min(updraft1, 1.0f)));
                c1_[i] += cond1;
                q1_[i] -= cond1;
                p1_[i] += cond1 * params_.upperPressureFeedback;
            } else if (c1_[i] > 0.0f) {
                const float evap1 = c1_[i] * params_.evapRate * 0.55f;
                c1_[i] = std::max(0.0f, c1_[i] - evap1);
                q1_[i] += evap1 * 0.50f;
            }
            const float rain1 = c1_[i] * params_.rainRate * 0.5f;
            c1_[i] = std::max(0.0f, c1_[i] - rain1);
            w1_[i] = clampf(w1_[i] * 0.990f + rain1 * 4.0f, 0.0f, 1.5f);

            const float srcMask = clampf(src0_[i], 0.0f, 1.0f);
            const float relax = params_.moistureRelax * (1.0f - srcMask);
            q0_[i] += (params_.backgroundHumidity - q0_[i]) * relax;
            q1_[i] += (params_.upperBackground - q1_[i]) * relax * 0.8f;
            p0_[i] = clampf(p0_[i] * (1.0f - params_.pressureDamp), -1.20f, 0.60f);
            p1_[i] = clampf(p1_[i] * (1.0f - params_.pressureDamp), -0.80f, 1.00f);
            q0_[i] = clampf(q0_[i], 0.0f, 1.25f);
            q1_[i] = clampf(q1_[i], 0.0f, 1.25f);
            c0_[i] = clampf(c0_[i], 0.0f, 1.35f);
            c1_[i] = clampf(c1_[i], 0.0f, 1.35f);
        }
    }

    updateStats();
}

void WeatherSimulation::updateStats() {
    Stats s;
    double sumLow = 0.0;
    double sumHigh = 0.0;
    int cloudCells = 0;
    float maxCloud = 0.0f;
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const int i = y * N + x;
            const float cloudWater = c0_[i] + 0.85f * c1_[i];
            if (cloudWater > 0.03f) {
                ++cloudCells;
            }
            maxCloud = std::max(maxCloud, cloudWater);
            sumLow += std::sqrt(u0_[i] * u0_[i] + v0_[i] * v0_[i]);
            sumHigh += std::sqrt(u1_[i] * u1_[i] + v1_[i] * v1_[i]);
        }
    }
    s.cloudFraction = static_cast<float>(cloudCells) / static_cast<float>(kPixelCount);
    s.meanWindLow = static_cast<float>(sumLow / static_cast<double>(kPixelCount));
    s.meanWindHigh = static_cast<float>(sumHigh / static_cast<double>(kPixelCount));
    s.maxCloud = maxCloud;
    stats_ = s;
}

void WeatherSimulation::writeRgba(uint8_t* outRgba) const {
    if (outRgba == nullptr) {
        return;
    }
    for (int i = 0; i < kPixelCount; ++i) {
        const float cloudWater = clampf(c0_[i] + 0.85f * c1_[i], 0.0f, 1.5f);
        const float cov = cloudWater > 0.02f ? smoothStep(0.02f, 0.30f, cloudWater) : 0.0f;
        const float conv = clampf(energy_[i] + c1_[i] * 0.90f, 0.0f, 1.5f);
        const float type = clampf(params_.typeBase + params_.typeBoost * conv, 0.0f, 1.0f);
        const float wet = clampf(cloudWater * 0.55f + c1_[i] * 0.35f + w0_[i] * 0.45f + w1_[i] * 0.35f, 0.0f, 1.0f);
        const float dx = u1_[i] - u0_[i];
        const float dy = v1_[i] - v0_[i];
        const float windDiff = std::sqrt(dx * dx + dy * dy);
        const float shearNorm = clampf((windDiff / std::max(params_.shearRef, 1.0e-3f) - 0.25f) * 0.75f, 0.0f, 1.0f);
        const float shear = clampf(params_.shearBase + params_.shearGain * shearNorm + c1_[i] * 0.55f, 0.0f, 1.0f);

        uint8_t* dst = outRgba + static_cast<size_t>(i) * kCellBytes;
        dst[0] = static_cast<uint8_t>(clampf(cov * 255.0f + 0.5f, 0.0f, 255.0f));
        dst[1] = static_cast<uint8_t>(clampf(type * 255.0f + 0.5f, 0.0f, 255.0f));
        dst[2] = static_cast<uint8_t>(clampf(wet * 255.0f + 0.5f, 0.0f, 255.0f));
        dst[3] = static_cast<uint8_t>(clampf(shear * 255.0f + 0.5f, 0.0f, 255.0f));
    }
}
