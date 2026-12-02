#include "audio_engine/ebu_r128.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace nekotune::audio {
namespace {

// The two 48 kHz K-weighting sections from BS.1770-5 Annex 1.
constexpr BiquadCoefficients Shelf{1.53512485958697, -2.69169618940638, 1.19839281085285,
                                  -1.69065929318241, 0.73248077421585};
constexpr BiquadCoefficients HighPass{1, -2, 1, -1.99004745483398, 0.99007225036621};
constexpr double LoudnessOffset = -0.691;
constexpr std::size_t HopFrames = EbuR128::SampleRate / 10;

} // namespace

EbuR128::EbuR128() { m_detector.prepare(Channels); }

bool EbuR128::push(std::span<const float> pcm) {
    if (m_finished || pcm.size() % Channels ||
        !std::all_of(pcm.begin(), pcm.end(), [](float sample) { return std::isfinite(sample); }))
        return false;

    const double absoluteGate = std::pow(10., (-70 - LoudnessOffset) / 10);
    for (std::size_t index = 0; index < pcm.size(); index += Channels) {
        const auto frame = pcm.subspan(index, Channels);
        m_truePeak = std::max(m_truePeak, double(m_detector.push(frame)));
        for (std::size_t channel = 0; channel < Channels; ++channel) {
            auto &state = m_weighting[channel];
            const double weighted = state[1].process(state[0].process(frame[channel], Shelf), HighPass);
            m_hopEnergies[m_hop] += weighted * weighted;
        }
        if (++m_hopFrames == HopFrames) {
            m_fullHops = std::min(m_fullHops + 1, m_hopEnergies.size());
            if (m_fullHops == m_hopEnergies.size()) {
                const double energy = std::accumulate(m_hopEnergies.begin(), m_hopEnergies.end(), 0.) /
                                      (HopFrames * m_hopEnergies.size());
                if (energy > absoluteGate)
                    m_gateBlocks.push_back(energy);
            }
            m_hop = (m_hop + 1) % m_hopEnergies.size();
            m_hopEnergies[m_hop] = 0;
            m_hopFrames = 0;
        }
    }
    return true;
}

void EbuR128::finish() noexcept {
    if (m_finished)
        return;
    constexpr std::array<float, Channels> silence{};
    for (std::size_t frame = 1; frame < TruePeakDetector::Taps; ++frame)
        m_truePeak = std::max(m_truePeak, double(m_detector.push(silence)));
    m_finished = true;
}

std::optional<double> EbuR128::integratedLufs() const noexcept {
    if (m_gateBlocks.empty())
        return {};
    const double relativeGate = std::accumulate(m_gateBlocks.begin(), m_gateBlocks.end(), 0.) /
                                (10 * double(m_gateBlocks.size()));
    double energy = 0;
    std::size_t count = 0;
    for (double block : m_gateBlocks) {
        if (block > relativeGate) {
            energy += block;
            ++count;
        }
    }
    return LoudnessOffset + 10 * std::log10(energy / double(count));
}

} // namespace nekotune::audio
