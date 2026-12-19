#pragma once

#include <cstdint>
#include <vector>

// CPU two-layer 2D weather simulation for the RDR2-style cloud scene.
//
// Two coupled layers (low cloud-level + upper troposphere) evolve pressure,
// wind, humidity, cloud water and precipitation on a periodic 128x128 grid:
//   * pressure gradients drive geostrophic + frictional inflow wind;
//   * wind advects pressure / humidity / cloud fields (semi-Lagrangian);
//   * low-level convergence and low pressure produce updrafts, condensation
//     lowers the low-layer pressure (feedback), and strong updrafts loft
//     moisture into the upper layer where shear / anvil clouds form.
// Localized moisture sources keep the cloud field sparse: large clear gaps
// separate distinct cloud clusters instead of a continuous overcast layer.
class WeatherSimulation {
public:
    static constexpr int kGridSize = 128;
    static constexpr int kCellBytes = 4;
    static constexpr int kPixelCount = kGridSize * kGridSize;
    static constexpr int kBufferBytes = kPixelCount * kCellBytes;

    enum class Regime : int {
        Cumulus = 0,       // sparse fair-weather cumulus
        Stratus = 1,       // shallow stratus / stratocumulus patches
        Congestus = 2,     // towering cumulus congestus
        Cumulonimbus = 3,  // localized storm cells with strong upper shear
    };

    struct Stats {
        float cloudFraction = 0.0f;  // fraction of texels with coverage > 0
        float meanWindLow = 0.0f;    // cells per simulation step
        float meanWindHigh = 0.0f;
        float maxCloud = 0.0f;
    };

    WeatherSimulation();

    void reset(Regime regime, uint32_t seed);
    void step();
    // Packs the current state into RGBA8:
    //   R = local cloud coverage (0 outside clusters), G = cloud type (0
    //   stratus .. 0.5 cumulus .. 1 cumulonimbus), B = wetness / precipitation,
    //   A = wind shear / upper-layer activity.
    void writeRgba(uint8_t* outRgba) const;
    Stats stats() const { return stats_; }
    Regime regime() const { return regime_; }

private:
    struct Params {
        // Layer base winds (cells per simulation step).
        float baseU0 = 0.0f, baseV0 = 0.0f;
        float baseU1 = 0.0f, baseV1 = 0.0f;
        // Pressure gradient -> wind response.
        float geoGain0 = 0.0f, inflowGain0 = 0.0f;
        float geoGain1 = 0.0f, inflowGain1 = 0.0f;
        float windRelax0 = 0.0f, windRelax1 = 0.0f;
        // Pressure / moisture dynamics.
        float pressureDamp = 0.0f;
        float pressureFeedback = 0.0f;
        float upperPressureFeedback = 0.0f;
        float satLow = 0.0f, satHigh = 0.0f;
        float condRateLow = 0.0f, condRateHigh = 0.0f;
        float evapRate = 0.0f;
        float rainRate = 0.0f;
        float fluxRate = 0.0f;
        float sourceRate = 0.0f;
        float sourceRadiusMin = 0.0f, sourceRadiusMax = 0.0f;
        float sourceHumidity = 0.0f;
        float backgroundHumidity = 0.0f;
        float moistureRelax = 0.005f;   // clears stray moisture away from local sources
        float upperInitial = 0.0f;
        float upperBackground = 0.0f;
        float pressureSeed = 0.0f;
        float convScale = 0.0f;
        float pressureLiftScale = 0.0f;
        float liftSatReduction = 0.0f;
        float typeBase = 0.0f, typeBoost = 0.0f;
        float shearBase = 0.0f, shearGain = 0.0f, shearRef = 0.05f;
        int sourceCount = 0;
    };

    static Params paramsFor(Regime regime);
    inline int index(int x, int y) const {
        x = (x + kGridSize) % kGridSize;
        y = (y + kGridSize) % kGridSize;
        return y * kGridSize + x;
    }
    float samplePeriodic(const std::vector<float>& field, float x, float y) const;
    void advect(std::vector<float>& field, const std::vector<float>& u, const std::vector<float>& v);
    void diffuse(std::vector<float>& field, float amount);
    void updateStats();

    Regime regime_ = Regime::Cumulus;
    Params params_;
    Stats stats_;

    std::vector<float> p0_, p1_;   // pressure anomalies
    std::vector<float> q0_, q1_;   // humidity / moisture
    std::vector<float> c0_, c1_;   // cloud water (low / upper)
    std::vector<float> w0_, w1_;   // precipitation / wetness accumulator
    std::vector<float> u0_, v0_;   // low-layer wind (cells / step)
    std::vector<float> u1_, v1_;   // upper-layer wind
    std::vector<float> src0_, src1_; // localized moisture source maps
    std::vector<float> energy_;    // normalized updraft / convection energy
    std::vector<float> tmp_;
};
