#pragma once

#include "audio_engine/dsp_chain.h"

#include <algorithm>

namespace nekotune::audio {

// Control-thread coefficients, represented without padding for the rack mailbox.
struct EffectCoefficients {
    std::array<double, 7> compressor;
    std::array<double, 2> crossfeed;
    std::array<double, 2> stereoField;
    std::array<double, 4> channelMatrix;
};

EffectCoefficients effectCoefficients(const EffectSettings &settings, int rate) noexcept;

template <std::size_t N> class EffectRamp {
  public:
    void configure(const std::array<double, N> &target, std::size_t frames) noexcept {
        if (!frames) {
            m_current = m_target = target;
            m_remaining = 0;
        } else if (target != m_target) {
            m_target = target;
            m_remaining = frames;
            for (std::size_t i = 0; i < N; ++i)
                m_step[i] = (m_target[i] - m_current[i]) / double(frames);
        }
    }

    const std::array<double, N> &next() noexcept {
        if (m_remaining) {
            if (--m_remaining == 0)
                m_current = m_target;
            else
                for (std::size_t i = 0; i < N; ++i)
                    m_current[i] += m_step[i];
        }
        return m_current;
    }

  private:
    std::array<double, N> m_current{}, m_target{}, m_step{};
    std::size_t m_remaining = 0;
};

template <std::size_t N, std::size_t MinChannels = 2> class BuiltinEffect : public IDspModule {
  public:
    void prepare(int, std::size_t, std::size_t channels) override { m_channels = channels; reset(); }
    void reset() noexcept override {}
    bool isActive() const noexcept override { return m_channels >= MinChannels; }
    bool hasClippingRisk() const noexcept override { return m_clippingRisk; }
    std::size_t latencyFrames() const noexcept override { return 0; }

    void configure(const std::array<double, N> &parameters, std::size_t rampFrames, bool clippingRisk = false) noexcept {
        m_parameters.configure(parameters, rampFrames);
        m_clippingRisk = clippingRisk;
    }

  protected:
    std::size_t m_channels = 0;
    EffectRamp<N> m_parameters;

  private:
    bool m_clippingRisk = false;
};

class Compressor final : public BuiltinEffect<7, 1> {
  public:
    void reset() noexcept override { m_reduction = 0; }
    void beginBlock() noexcept { m_peakReduction = 0; }
    float peakReductionDb() const noexcept { return m_peakReduction; }
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override;

  private:
    double m_reduction = 0;
    float m_peakReduction = 0;
};

class Crossfeed final : public BuiltinEffect<2> {
  public:
    void reset() noexcept override { m_lowSide = 0; }
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override;

  private:
    double m_lowSide = 0;
};

class StereoField final : public BuiltinEffect<2> {
  public:
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override;
};

class ChannelMatrix final : public BuiltinEffect<4> {
  public:
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override;
};

} // namespace nekotune::audio
