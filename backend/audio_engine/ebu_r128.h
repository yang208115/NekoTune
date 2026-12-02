#pragma once

#include "audio_engine/biquad.h"
#include "audio_engine/true_peak.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace nekotune::audio {

// Integrated BS.1770 loudness and true peak for normalized 48 kHz stereo PCM.
class EbuR128 final {
  public:
    static constexpr int SampleRate = 48000;
    static constexpr std::size_t Channels = 2;

    EbuR128();
    bool push(std::span<const float> interleaved);
    // Flush the interpolator without adding samples to the loudness gate.
    void finish() noexcept;
    std::optional<double> integratedLufs() const noexcept;
    double truePeak() const noexcept { return m_truePeak; }

  private:
    TruePeakDetector m_detector;
    std::array<std::array<BiquadState, 2>, Channels> m_weighting{};
    std::array<double, 4> m_hopEnergies{};
    std::vector<double> m_gateBlocks;
    std::size_t m_hopFrames = 0;
    std::size_t m_hop = 0;
    std::size_t m_fullHops = 0;
    double m_truePeak = 0;
    bool m_finished = false;
};

} // namespace nekotune::audio
