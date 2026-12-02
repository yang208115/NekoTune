#include "audio_engine/signal_telemetry.h"

#include <algorithm>
#include <cmath>

namespace nekotune::audio {

void LevelStats::observe(std::span<const float> pcm) noexcept {
    for (const float sample : pcm) {
        peak = std::max(peak, std::abs(sample));
        sumSquares += double(sample) * sample;
    }
    samples += pcm.size();
}

float LevelStats::rms() const noexcept {
    return samples ? float(std::sqrt(sumSquares / double(samples))) : 0;
}

} // namespace nekotune::audio
