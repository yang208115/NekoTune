#include "audio_engine/true_peak.h"

#include <algorithm>
#include <cmath>

namespace nekotune::audio {
namespace {

// ITU-R BS.1770-5 Annex 2, expressed as exact multiples of 1/8192.
constexpr std::array<std::array<int, TruePeakDetector::Taps>, 4> Interpolator{{
    {14, 90, -161, 272, -487, 1125, 7964, -838, 390, -218, 122, -68},
    {-239, 240, -424, 730, -1364, 3810, 6388, -1641, 832, -477, 271, -155},
    {-155, 271, -477, 832, -1641, 6388, 3810, -1364, 730, -424, 240, -239},
    {-68, 122, -218, 390, -838, 7964, 1125, -487, 272, -161, 90, 14},
}};

} // namespace

void TruePeakDetector::prepare(std::size_t channels) {
    m_history.resize(channels);
    reset();
}

void TruePeakDetector::reset() noexcept {
    std::fill(m_history.begin(), m_history.end(), History{});
    m_write = 0;
}

float TruePeakDetector::push(std::span<const float> frame) noexcept {
    float peak = 0;
    for (std::size_t channel = 0; channel < m_history.size(); ++channel) {
        const float sample = frame[channel];
        auto &history = m_history[channel];
        history[m_write] = history[m_write + Taps] = sample;
        const float *window = history.data() + m_write + 1;
        peak = std::max(peak, std::abs(sample));
        for (const auto &phase : Interpolator) {
            double value = 0;
            for (std::size_t tap = 0; tap < Taps; ++tap)
                value += double(window[tap]) * phase[tap];
            peak = std::max(peak, float(std::abs(value) / 8192));
        }
    }
    m_write = (m_write + 1) % Taps;
    return peak;
}

} // namespace nekotune::audio
