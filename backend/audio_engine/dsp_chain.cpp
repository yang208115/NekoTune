#include "audio_engine/dsp_chain.h"
#include "audio_engine/biquad.h"
#include "audio_engine/true_peak.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace nekotune::audio {
namespace {

constexpr BiquadCoefficients Identity{1, 0, 0, 0, 0};
using Bands = std::array<BiquadCoefficients, EqualizerFrequencies.size()>;

struct Snapshot {
    Bands bands;
    double preamp;
    double headroom;
    // Each nonzero nibble specifies an active slot plus one, in processing order.
    std::uint64_t route;
    std::uint64_t limiter;
    std::uint64_t meter;
};

class SettingsMailbox {
  public:
    void publish(const Snapshot &settings) noexcept {
        const auto words = std::bit_cast<Words>(settings);
        m_sequence.fetch_add(1);
        for (std::size_t i = 0; i < words.size(); ++i)
            m_words[i].store(words[i]);
        m_sequence.fetch_add(1);
    }

    bool read(std::uint64_t &lastRead, Snapshot &settings) const noexcept {
        const auto before = m_sequence.load();
        if ((before & 1) || before == lastRead)
            return false;
        Words words;
        for (std::size_t i = 0; i < words.size(); ++i)
            words[i] = m_words[i].load();
        if (before != m_sequence.load())
            return false;
        settings = std::bit_cast<Snapshot>(words);
        lastRead = before;
        return true;
    }

  private:
    // Atomic payload words keep concurrent reads defined in C++. Sequential
    // consistency orders both sequence checks around the entire payload.
    // One failed read defers the update to the next block.
    using Words = std::array<std::uint64_t, sizeof(Snapshot) / sizeof(std::uint64_t)>;
    static_assert(sizeof(Snapshot) == sizeof(Bands) + 5 * sizeof(std::uint64_t));
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::atomic<std::uint64_t> m_sequence{0};
    std::array<std::atomic<std::uint64_t>, Words{}.size()> m_words{};
};

double linearGain(double db) noexcept { return std::pow(10., db / 20); }

BiquadCoefficients peaking(double frequency, double rate, double db) noexcept {
    if (db == 0 || 2 * frequency >= rate)
        return Identity;
    // RBJ peaking EQ with the legacy one-octave bandwidth.
    const double angle = 2 * std::numbers::pi * frequency / rate;
    const double sine = std::sin(angle);
    // Bound the normalized section away from unit poles as the band
    // approaches Nyquist at unusual device sample rates.
    const double alpha = std::min(sine * std::sinh(std::numbers::ln2 / 2 * angle / sine), 1e8);
    const double amplitude = linearGain(db / 2);
    const double a0 = 1 + alpha / amplitude;
    const double a1 = -2 * std::cos(angle) / a0;
    return {(1 + alpha * amplitude) / a0, a1, (1 - alpha * amplitude) / a0, a1,
            (1 - alpha / amplitude) / a0};
}

class Equalizer final : public IDspModule {
  public:
    void prepare(int, std::size_t, std::size_t channels) override { m_states.resize(channels); }
    void reset() noexcept override {
        std::fill(m_states.begin(), m_states.end(), ChannelState{});
        m_current.fill(Identity);
        m_preamp = 1;
        m_remaining = 0;
    }
    void configure(const Snapshot &settings, std::size_t rampFrames) noexcept {
        m_target = settings.bands;
        m_targetPreamp = settings.preamp;
        m_remaining = rampFrames;
        if (!m_remaining) {
            m_current = m_target;
            m_preamp = m_targetPreamp;
        }
        m_clippingRisk = m_targetPreamp > 1 ||
                         std::any_of(m_target.begin(), m_target.end(), [](const auto &band) { return band[0] > 1; });
    }
    void processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept override {
        const auto channels = m_states.size();
        for (std::size_t frame = start; frame < start + frames; ++frame) {
            if (m_remaining) {
                const double step = 1. / double(m_remaining--);
                for (std::size_t band = 0; band < m_current.size(); ++band)
                    for (std::size_t i = 0; i < m_current[band].size(); ++i)
                        m_current[band][i] = std::lerp(m_current[band][i], m_target[band][i], step);
                m_preamp = std::lerp(m_preamp, m_targetPreamp, step);
            }
            for (std::size_t channel = 0; channel < channels; ++channel) {
                auto &sample = buffer[frame * channels + channel];
                double value = sample * m_preamp;
                for (std::size_t band = 0; band < m_current.size(); ++band)
                    value = m_states[channel][band].process(value, m_current[band]);
                sample = float(value);
            }
        }
    }
    bool isActive() const noexcept override { return true; }
    bool hasClippingRisk() const noexcept override { return m_clippingRisk; }
    std::size_t latencyFrames() const noexcept override { return 0; }

  private:
    using ChannelState = std::array<BiquadState, EqualizerFrequencies.size()>;
    std::vector<ChannelState> m_states;
    Bands m_current{}, m_target{};
    double m_preamp = 1, m_targetPreamp = 1;
    std::size_t m_remaining = 0;
    bool m_clippingRisk = false;
};

class Limiter final : public IDspModule {
  public:
    void prepare(int rate, std::size_t, std::size_t channels) override {
        m_channels = channels;
        m_latency = std::max<std::size_t>(1, (std::size_t(rate) + 125) / 250); // 4 ms
        m_delay.resize(m_latency * channels);
        m_peaks.resize(m_latency + 2);
        // Leave time to observe the full FIR window before its earliest
        // contributing sample reaches the output.
        const auto attackBudget = m_latency > TruePeakDetector::Taps ? m_latency - TruePeakDetector::Taps : 1;
        m_attack.resize(std::clamp<std::size_t>(rate / 1000, 1, attackBudget));
        m_detector.prepare(channels);
        m_release = -std::expm1(-1. / (.050 * rate));
        reset();
    }
    void reset() noexcept override {
        std::fill(m_delay.begin(), m_delay.end(), 0.f);
        std::fill(m_attack.begin(), m_attack.end(), 1.);
        m_detector.reset();
        m_write = m_head = m_tail = m_attackIndex = 0;
        m_frame = 0;
        m_releasedGain = 1;
        m_gainSum = double(m_attack.size());
    }
    void processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept override {
        for (std::size_t i = start; i < start + frames; ++i)
            processFrame(buffer.subspan(i * m_channels, m_channels), 1);
    }
    void processFrame(std::span<float> frame, float mix) noexcept {
        const float peak = m_detector.push(frame);
        // Keep the largest reconstructed peak until the last contributing
        // input sample has left the delay line.
        if (m_head != m_tail && m_peaks[m_head].frame + m_latency < m_frame)
            m_head = (m_head + 1) % m_peaks.size();
        while (m_head != m_tail) {
            const auto back = (m_tail + m_peaks.size() - 1) % m_peaks.size();
            if (m_peaks[back].peak > peak)
                break;
            m_tail = back;
        }
        m_peaks[m_tail] = {m_frame++, peak};
        m_tail = (m_tail + 1) % m_peaks.size();

        constexpr double ceiling = .8912509381337456; // -1 dBTP margin for interpolation and gain changes
        const double maximum = m_peaks[m_head].peak;
        const double required = maximum > ceiling ? ceiling / maximum : 1.;
        m_releasedGain = std::min(required, m_releasedGain + (1 - m_releasedGain) * m_release);
        m_gainSum += m_releasedGain - m_attack[m_attackIndex];
        m_attack[m_attackIndex] = m_releasedGain;
        m_attackIndex = (m_attackIndex + 1) % m_attack.size();
        const double gain = std::clamp(m_gainSum / double(m_attack.size()), 0., 1.);
        for (std::size_t channel = 0; channel < m_channels; ++channel) {
            float &delayed = m_delay[m_write * m_channels + channel];
            const float wet = float(delayed * gain);
            delayed = frame[channel];
            frame[channel] = std::lerp(frame[channel], wet, mix);
        }
        m_write = (m_write + 1) % m_latency;
    }
    bool isActive() const noexcept override { return true; }
    bool hasClippingRisk() const noexcept override { return false; }
    std::size_t latencyFrames() const noexcept override { return m_latency; }

  private:
    struct Peak {
        std::uint64_t frame;
        float peak;
    };
    TruePeakDetector m_detector;
    std::vector<float> m_delay;
    std::vector<Peak> m_peaks;
    std::vector<double> m_attack;
    std::size_t m_channels = 0, m_latency = 0, m_write = 0, m_head = 0, m_tail = 0, m_attackIndex = 0;
    std::uint64_t m_frame = 0;
    double m_release = 0, m_releasedGain = 1, m_gainSum = 0;
};

} // namespace

struct DspChain::Impl {
    Equalizer eq;
    Limiter limiter;
    std::array<IDspModule *, MaxEffects> modules{&eq};
    std::size_t moduleCount = 1;
    std::uint32_t available = 0;
    int rate = 0;
    std::size_t channels = 0, maxBlock = 0, fadeFrames = 0;
    std::vector<float> wet;
    SettingsMailbox mailbox;
    Snapshot target{};
    std::uint64_t lastRead = 0, route = 0;
    std::size_t rackMix = 0, fadeOutStart = 0, limiterMix = 0, limiterWarmup = 0;
    std::size_t rackLatency = 0;
    bool started = false, limiterRunning = false;
    double headroom = 1, targetHeadroom = 1;
    std::size_t headroomRamp = 0;
    static_assert(std::atomic<float>::is_always_lock_free);
    std::atomic<float> peak{0};

    static unsigned slot(std::uint64_t route) noexcept { return unsigned(route & 15) - 1; }

    void selectRack() noexcept {
        for (auto old = route; old; old >>= 4)
            modules[slot(old)]->reset();
        route = target.route;
        rackLatency = 0;
        for (auto next = route; next; next >>= 4)
            rackLatency += modules[slot(next)]->latencyFrames();
        eq.configure(target, 0);
        headroom = targetHeadroom = target.headroom;
        headroomRamp = 0;
    }

    void readSettings() noexcept {
        Snapshot next;
        if (mailbox.read(lastRead, next)) {
            if (target.meter && !next.meter)
                peak.store(0, std::memory_order_relaxed);
            if (started && route == next.route) {
                if (target.bands != next.bands || target.preamp != next.preamp)
                    eq.configure(next, fadeFrames);
                if (targetHeadroom != next.headroom) {
                    targetHeadroom = next.headroom;
                    headroomRamp = fadeFrames;
                }
            }
            target = next;
        }
        if (!started) {
            selectRack();
            rackMix = route ? fadeFrames : 0;
            limiterRunning = target.limiter;
            limiterMix = target.limiter ? fadeFrames : 0;
            started = true;
        }
    }

    void processRack(std::span<float> pcm) noexcept {
        while (!pcm.empty()) {
            if (!fadeOutStart && route != target.route) {
                if (rackMix)
                    fadeOutStart = rackMix;
                else
                    selectRack();
            }
            if (!route)
                return;
            const bool fadingOut = fadeOutStart != 0;
            const auto frames = std::min(pcm.size() / channels, fadingOut ? rackMix : maxBlock);
            auto block = pcm.first(frames * channels);
            const bool blending = fadingOut || rackMix < fadeFrames;
            auto effect = blending ? std::span(wet).first(block.size()) : block;
            if (blending)
                std::copy(block.begin(), block.end(), effect.begin());
            if (fadingOut) {
                // Ramp input to silence so the outgoing rack can render its
                // remaining tail during the dry/wet crossfade.
                for (std::size_t i = 0; i < frames; ++i) {
                    const float send = float(rackMix - i) / float(fadeOutStart);
                    for (auto &sample : effect.subspan(i * channels, channels))
                        sample *= send;
                }
            }
            for (auto active = route; active; active >>= 4)
                modules[slot(active)]->processBlock(effect, 0, frames);

            if (headroomRamp || headroom != 1) {
                for (std::size_t i = 0; i < frames; ++i) {
                    if (headroomRamp)
                        headroom = std::lerp(headroom, targetHeadroom, 1. / double(headroomRamp--));
                    for (float &sample : effect.subspan(i * channels, channels))
                        sample = float(sample * headroom);
                }
            }
            if (blending) {
                for (std::size_t i = 0; i < frames; ++i) {
                    if (fadingOut)
                        --rackMix;
                    else
                        rackMix += rackMix < fadeFrames;
                    const float mix = float(rackMix) / float(fadeFrames);
                    for (std::size_t sample = i * channels; sample < (i + 1) * channels; ++sample)
                        block[sample] = std::lerp(block[sample], effect[sample], mix);
                }
            }
            pcm = pcm.subspan(block.size());
            if (fadingOut && rackMix == 0) {
                fadeOutStart = 0;
                selectRack();
            }
        }
    }

    void processLimiter(std::span<float> pcm) noexcept {
        if (target.limiter && !limiterRunning) {
            limiterRunning = true;
            limiterWarmup = limiter.latencyFrames();
        }
        if (!limiterRunning)
            return;
        if (target.limiter && limiterMix == fadeFrames) {
            limiter.processBlock(pcm, 0, pcm.size() / channels);
            return;
        }
        while (!pcm.empty()) {
            if (target.limiter) {
                if (limiterWarmup)
                    --limiterWarmup;
                else
                    limiterMix += limiterMix < fadeFrames;
            } else if (limiterMix) {
                --limiterMix;
            }
            if (!target.limiter && !limiterMix) {
                limiter.reset();
                limiterRunning = false;
                limiterWarmup = 0;
                return;
            }
            limiter.processFrame(pcm.first(channels), float(limiterMix) / float(fadeFrames));
            pcm = pcm.subspan(channels);
        }
    }
};

DspChain::DspChain(std::span<IDspModule *const> effects) : d(std::make_unique<Impl>()) {
    if (effects.size() >= MaxEffects)
        throw std::invalid_argument("Too many DSP effects");
    for (auto *effect : effects) {
        const auto end = d->modules.begin() + d->moduleCount;
        if (!effect || std::find(d->modules.begin(), end, effect) != end)
            throw std::invalid_argument("Invalid DSP effect");
        *end = effect;
        ++d->moduleCount;
    }
}

DspChain::~DspChain() = default;

void DspChain::prepare(int sampleRate, std::size_t maxBlockSize, std::size_t channels) {
    if (sampleRate <= 0 || !maxBlockSize || !channels || maxBlockSize > d->wet.max_size() / channels)
        throw std::invalid_argument("Invalid DSP format");
    d->rate = sampleRate;
    d->maxBlock = maxBlockSize;
    d->channels = channels;
    d->fadeFrames = std::max(1, sampleRate / 50);
    d->wet.resize(maxBlockSize * channels);
    d->available = 0;
    for (std::size_t i = 0; i < d->moduleCount; ++i) {
        d->modules[i]->prepare(sampleRate, maxBlockSize, channels);
        if (d->modules[i]->isActive())
            d->available |= 1u << i;
    }
    d->limiter.prepare(sampleRate, maxBlockSize, channels);
    publish({});
    d->mailbox.read(d->lastRead, d->target);
    reset();
}

void DspChain::reset() noexcept {
    for (std::size_t i = 0; i < d->moduleCount; ++i)
        d->modules[i]->reset();
    d->limiter.reset();
    d->started = d->limiterRunning = false;
    d->route = d->rackMix = d->fadeOutStart = d->rackLatency = d->limiterMix = d->limiterWarmup = 0;
    d->peak.store(0, std::memory_order_relaxed);
}

bool DspChain::publish(const RackSettings &settings) noexcept {
    if (!d->rate || settings.enabledEffects >> d->moduleCount || !std::isfinite(settings.preampDb))
        return false;
    Snapshot next{};
    std::uint32_t seen = 0;
    unsigned shift = 0;
    for (std::size_t i = 0; i < d->moduleCount; ++i) {
        const auto slot = settings.order[i];
        if (slot >= d->moduleCount || (seen & (1u << slot)))
            return false;
        seen |= 1u << slot;
        if (settings.enabledEffects & d->available & (1u << slot)) {
            next.route |= std::uint64_t(slot + 1) << shift;
            shift += 4;
        }
    }
    next.limiter = settings.limiterEnabled;
    next.meter = settings.meterEnabled;
    const bool eqOn = (settings.enabledEffects & EqualizerEffect) != 0;
    next.preamp = eqOn ? linearGain(std::clamp(settings.preampDb, -12., 12.)) : 1;
    double maxBoost = 0;
    for (std::size_t i = 0; i < next.bands.size(); ++i) {
        if (!std::isfinite(settings.gainsDb[i]))
            return false;
        const double gain = eqOn ? std::clamp(settings.gainsDb[i], -12., 12.) : 0;
        const int frequency = EqualizerFrequencies[i];
        next.bands[i] = peaking(frequency, d->rate, gain);
        if (frequency * 2 < d->rate)
            maxBoost = std::max(maxBoost, gain);
    }
    next.headroom = settings.autoHeadroom ? linearGain(-maxBoost) : 1;
    d->mailbox.publish(next);
    return true;
}

void DspChain::processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept {
    if (!d->channels || !frames || start > buffer.size() / d->channels ||
        frames > buffer.size() / d->channels - start)
        return;
    d->readSettings();
    if (!isActive())
        return;
    auto pcm = buffer.subspan(start * d->channels, frames * d->channels);
    while (!pcm.empty()) {
        const auto block = pcm.first(std::min(pcm.size(), d->wet.size()));
        d->processRack(block);
        d->processLimiter(block);
        pcm = pcm.subspan(block.size());
    }
    float peak = 0;
    if (d->target.meter)
        for (float sample : buffer.subspan(start * d->channels, frames * d->channels))
            peak = std::max(peak, std::abs(sample));
    d->peak.store(peak, std::memory_order_relaxed);
}

bool DspChain::isActive() const noexcept {
    return d->route || d->target.route || d->limiterRunning || d->target.limiter || d->target.meter;
}

bool DspChain::hasClippingRisk() const noexcept {
    if (d->limiterMix && d->limiterMix == d->fadeFrames)
        return false;
    for (auto active = d->route; active; active >>= 4)
        if (d->modules[Impl::slot(active)]->hasClippingRisk())
            return true;
    return false;
}

std::size_t DspChain::latencyFrames() const noexcept {
    return d->rackLatency + (d->limiterRunning ? d->limiter.latencyFrames() : 0);
}

std::size_t DspChain::lookaheadLatencyFrames() const noexcept { return d->limiter.latencyFrames(); }

float DspChain::peakLevel() const noexcept { return d->peak.load(std::memory_order_relaxed); }

} // namespace nekotune::audio
