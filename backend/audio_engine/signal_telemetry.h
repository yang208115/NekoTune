#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace nekotune::audio {

struct RackStatus {
    // Nonzero nibbles contain slot + 1, from first to last in processing order.
    std::uint64_t route = 0;
    std::uint32_t clippingRiskMask = 0;
    float headroomGain = 1;
    bool limiterActive = false;
    std::size_t convolutionTaps = 0, convolutionLatencyFrames = 0;
    bool operator==(const RackStatus &) const = default;
};

struct DspObservation {
    RackStatus rack;
    // Associates numeric extension slots with the host's matching catalogue.
    std::uint64_t rackRevision = 0;
    float compressorGainReductionDb = 0;
    float limiterGainReductionDb = 0;
    bool headroomEngaged = false;
    bool preLimiterOverload = false;
};

struct LevelStats {
    float peak = 0;
    double sumSquares = 0;
    std::uint64_t samples = 0;
    void observe(std::span<const float> pcm) noexcept;
    float rms() const noexcept;
};

struct SignalTelemetry {
    DspObservation dsp;
    float peak = 0;
    float rms = 0;
    bool clipped = false;
};

} // namespace nekotune::audio
