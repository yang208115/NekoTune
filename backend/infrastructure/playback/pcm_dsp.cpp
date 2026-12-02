#include "infrastructure/playback/pcm_dsp.h"
#include "audio_engine/dsp_chain.h"
#include <algorithm>
#include <cmath>

namespace nekotune {

void PcmGainEnvelope::setGain(double db, int sampleRate, bool immediate) {
    const double value = std::pow(10.0, std::clamp(db, -120.0, 60.0) / 20);
    if (immediate) { current = target = value; remaining = 0; return; }
    if (target == value) return;
    target = value;
    remaining = std::max(1, sampleRate / 50);
    step = (target - current) / remaining;
}
float PcmGainEnvelope::next() {
    if (remaining && --remaining == 0) current = target;
    else if (remaining) current += step;
    return float(current);
}
struct PcmDsp::Impl {
    explicit Impl(int rate, LatencyOutput mode) {
        chain.prepare(rate, 1024, 2);
        tail.resize(chain.lookaheadLatencyFrames() * 2);
        priming = mode == LatencyOutput::TrimPriming ? tail.size() : 0;
        outputLatency = (tail.size() - priming) / 2;
    }

    std::span<const float> filter(std::span<float> samples) {
        if (samples.size() % 2) {
            problem = QStringLiteral("Incomplete stereo DSP frame");
            return {};
        }
        if (!problem.isEmpty() || samples.empty())
            return {};
        chain.processBlock(samples, 0, samples.size() / 2);
        if (!std::all_of(samples.begin(), samples.end(), [](float sample) { return std::isfinite(sample); })) {
            problem = QStringLiteral("Non-finite DSP output");
            return {};
        }
        const auto skip = std::min(samples.size(), priming);
        priming -= skip;
        return samples.subspan(skip);
    }

    audio::DspChain chain;
    std::vector<float> tail;
    std::size_t priming = 0, outputLatency = 0;
    bool finished = false;
    QString problem;
};

PcmDsp::PcmDsp(int rate, LatencyOutput mode) : d(std::make_unique<Impl>(rate, mode)) {
    setSettings({});
}
PcmDsp::~PcmDsp() = default;

audio::RackSettings playbackRackSettings(const EqualizerSettings &settings, const audio::EffectsRackSettings &effects) {
    audio::RackSettings rack;
    rack.effects = effects.effects;
    // Arrange the built-ins without changing the reserved order entries.
    for (std::size_t i = 0; i < effects.order.size(); ++i)
        rack.order[static_cast<unsigned>(audio::BuiltinEffectOrder[i])] = static_cast<unsigned>(effects.order[i]);
    rack.enabledEffects = settings.enabled ? audio::EqualizerEffect : 0;
    rack.autoHeadroom = settings.autoHeadroom;
    rack.preampDb = settings.preampDb;
    rack.gainsDb = settings.gains;
    if (settings.parametricMode && settings.parametric) {
        rack.parametricBands = settings.parametric->preset.bands;
        rack.preampDb = settings.parametric->preset.preampDb;
        rack.autoHeadroom = settings.parametric->autoHeadroom;
    }
    // Output protection remains engaged independently of the EQ switch.
    rack.limiterEnabled = true;
    return rack;
}

void PcmDsp::setSettings(const EqualizerSettings &settings, const audio::EffectsRackSettings &effects) {
    if (!d->chain.publish(playbackRackSettings(settings, effects)))
        d->problem = QStringLiteral("Invalid DSP settings");
}

QString PcmDsp::error() const { return d->problem; }

std::size_t PcmDsp::latencyFrames() const noexcept { return d->outputLatency; }

std::span<const float> PcmDsp::processInPlace(std::span<float> samples) {
    return d->finished ? std::span<const float>{} : d->filter(samples);
}

std::span<const float> PcmDsp::drain() {
    if (d->finished)
        return {};
    d->finished = true;
    return d->filter(d->tail);
}

std::vector<float> PcmDsp::process(std::span<const float> samples) {
    std::vector<float> output(samples.begin(), samples.end());
    const auto rendered = processInPlace(output);
    if (rendered.empty())
        return {};
    output.erase(output.begin(), output.end() - rendered.size());
    return output;
}

std::vector<float> PcmDsp::finish() {
    const auto output = drain();
    return {output.begin(), output.end()};
}
} // namespace nekotune
