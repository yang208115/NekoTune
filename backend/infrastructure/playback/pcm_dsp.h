#pragma once
#include "domain/playback/audio_settings.h"
#include <memory>
#include <span>
#include <vector>
namespace nekotune {
namespace audio { struct RackSettings; }
audio::RackSettings playbackRackSettings(const EqualizerSettings &settings,
                                         const audio::EffectsRackSettings &effects = {});
// Per-source gain precedes mixing; the shared EQ and limiter remain after mixing.
class PcmGainEnvelope final {
  public:
    void setGain(double db, int sampleRate, bool immediate = false);
    float next();
  private:
    double current = 1, target = 1, step = 0;
    int remaining = 0;
};
// Adapter for the continuous stereo playback stream.
class PcmDsp final {
  public:
    enum class LatencyOutput { TrimPriming, IncludePriming };
    explicit PcmDsp(int sampleRate, LatencyOutput mode = LatencyOutput::TrimPriming);
    ~PcmDsp();
    void setSettings(const EqualizerSettings &settings, const audio::EffectsRackSettings &effects = {});
    std::vector<float> process(std::span<const float> samples);
    std::vector<float> finish();
    std::span<const float> processInPlace(std::span<float> samples);
    std::span<const float> drain();
    std::size_t latencyFrames() const noexcept;
    QString error() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace nekotune
