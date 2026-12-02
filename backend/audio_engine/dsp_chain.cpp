#include "audio_engine/dsp_chain.h"
#include "audio_engine/biquad.h"
#include "audio_engine/builtin_effects.h"
#include "audio_engine/convolution.h"
#include "audio_engine/true_peak.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace nekotune::audio {
namespace {

using Filters = std::array<EqFilter, MaxEqBands>;
static_assert(sizeof(EqFilter) == 4 * sizeof(std::uint64_t));

struct Snapshot {
    Filters filters;
    std::uint64_t enabledBands;
    double preamp;
    double headroom;
    // Each nonzero nibble specifies an active slot plus one, in processing order.
    std::uint64_t route;
    std::uint64_t limiter;
    std::uint64_t meter;
    std::uint64_t resetEpoch;
    double convolutionMix;
    EffectCoefficients effects;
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
    static_assert(sizeof(Snapshot) == sizeof(Filters) + 23 * sizeof(std::uint64_t));
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::atomic<std::uint64_t> m_sequence{0};
    std::array<std::atomic<std::uint64_t>, Words{}.size()> m_words{};
};

// Three slots have exclusive writer, reader and exchange ownership. The
// callback transfers slot indices only. Reference counts and destruction
// stay on the control thread. The epoch in the exchange word pairs the IR
// with the corresponding seqlock settings even during rapid publications.
class ImpulseMailbox {
  public:
    std::uint64_t publish(const std::shared_ptr<const PreparedImpulse> &impulse) noexcept {
        if (m_published == impulse.get())
            return m_writeEpoch;
        m_published = impulse.get();
        m_slots[m_write] = impulse;
        const auto published = (++m_writeEpoch << 2) | m_write;
        m_write = m_exchange.exchange(published, std::memory_order_acq_rel) & 3;
        m_slots[m_write].reset();
        return m_writeEpoch;
    }

    bool read(std::uint64_t epoch, const PreparedImpulse *&impulse) noexcept {
        if (epoch != m_readEpoch) {
            auto published = m_exchange.load(std::memory_order_acquire);
            if ((published >> 2) != epoch ||
                !m_exchange.compare_exchange_strong(published, m_read, std::memory_order_acq_rel))
                return false;
            m_read = published & 3;
            m_readEpoch = epoch;
        }
        impulse = m_slots[m_read].get();
        return true;
    }

  private:
    std::array<std::shared_ptr<const PreparedImpulse>, 3> m_slots;
    std::atomic<std::uint64_t> m_exchange{1};
    std::uint64_t m_write = 2, m_read = 0, m_writeEpoch = 0, m_readEpoch = 0;
    const PreparedImpulse *m_published = nullptr;
};

inline constexpr auto ConvolutionSlot = static_cast<unsigned>(RackEffect::Convolution);
inline constexpr auto ConvolutionEffect = effectBit(RackEffect::Convolution);

double linearGain(double db) noexcept { return std::pow(10., db / 20); }

bool filterClippingRisk(const EqFilter &filter) noexcept {
    return hasGain(filter.type) ? filter.gainDb > 0 : filter.type != EqType::Notch && filter.q > .7071067811865476;
}

bool compressorClippingRisk(const EffectCoefficients &values) noexcept {
    return values.compressor[5] > 1 && values.compressor[6] > 0;
}

bool crossfeedClippingRisk(const EffectCoefficients &values) noexcept {
    return values.crossfeed[0] > 0;
}

bool stereoFieldClippingRisk(const EffectCoefficients &values) noexcept {
    return std::max(values.stereoField[0], values.stereoField[1]) > 1;
}

class Equalizer final : public IDspModule {
  public:
    void prepare(int rate, std::size_t, std::size_t channels) override {
        m_rate = rate;
        m_states.resize(channels);
        m_rampQuanta = std::max(1, (rate / 50 + Quantum - 1) / Quantum);
    }
    void reset() noexcept override {
        std::fill(m_states.begin(), m_states.end(), ChannelState{});
        m_sections = {};
        m_used = m_quantumLeft = 0;
        m_updating = false;
        m_preamp = m_targetPreamp = 1;
        m_preampLeft = 0;
    }
    void configure(const Snapshot &settings, std::size_t rampFrames) noexcept {
        if (!rampFrames || m_targetPreamp != settings.preamp) {
            m_targetPreamp = settings.preamp;
            m_preampLeft = rampFrames;
            if (!rampFrames)
                m_preamp = m_targetPreamp;
        }
        m_clippingRisk = settings.preamp > 1;
        for (std::size_t i = 0; i < m_sections.size(); ++i) {
            auto &section = m_sections[i];
            const bool enabled = (settings.enabledBands & (1ull << i)) != 0;
            const auto &filter = settings.filters[i];
            m_clippingRisk |= enabled && filterClippingRisk(filter);
            if (section.requested == enabled && section.target == filter)
                continue;
            section.requested = enabled;
            section.target = filter;
            section.ramp = m_rampQuanta;
            if (rampFrames) {
                m_updating = true;
            } else {
                section.active = enabled;
                section.mix = enabled ? 1. : 0.;
                section.parameters = filter;
                section.coefficients = enabled ? design(filter) : IdentityBiquad;
            }
            if (enabled)
                m_used = std::max(m_used, i + 1);
        }
    }
    void processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept override {
        const auto channels = m_states.size();
        for (std::size_t frame = start; frame < start + frames; ++frame) {
            if (m_preampLeft)
                m_preamp = std::lerp(m_preamp, m_targetPreamp, 1. / double(m_preampLeft--));

            if (m_updating && !m_quantumLeft)
                beginQuantum();
            if (m_updating) {
                for (std::size_t i = 0; i < m_used; ++i) {
                    auto &section = m_sections[i];
                    if (!section.active)
                        continue;
                    section.mix += section.mixStep;
                    if (section.changingCoefficients)
                        for (std::size_t k = 0; k < section.coefficients.size(); ++k)
                            section.coefficients[k] += section.coefficientStep[k];
                }
                if (--m_quantumLeft == 0) {
                    // Snap to the calculated endpoint to avoid accumulating rounding error.
                    for (std::size_t i = 0; i < m_used; ++i) {
                        auto &section = m_sections[i];
                        if (section.active)
                            section.mix = section.endMix;
                        if (section.changingCoefficients)
                            section.coefficients = section.endCoefficients;
                    }
                }
            }
            for (std::size_t channel = 0; channel < channels; ++channel) {
                auto &sample = buffer[frame * channels + channel];
                double value = sample * m_preamp;
                for (std::size_t i = 0; i < m_used; ++i) {
                    const auto &section = m_sections[i];
                    if (section.active && (section.coefficients != IdentityBiquad || section.changingCoefficients)) {
                        const auto filtered = m_states[channel][i].process(value, section.coefficients);
                        value = std::lerp(value, filtered, section.mix);
                    }
                }
                sample = float(value);
            }
        }
    }
    bool isActive() const noexcept override { return true; }
    bool hasClippingRisk() const noexcept override { return m_clippingRisk; }
    std::size_t latencyFrames() const noexcept override { return 0; }
    std::uint64_t designs() const noexcept { return m_designs; }

  private:
    static constexpr int Quantum = 32;
    struct Section {
        EqFilter parameters, target;
        BiquadCoefficients coefficients = IdentityBiquad, endCoefficients{}, coefficientStep{};
        double mix = 0, endMix = 0, mixStep = 0;
        int ramp = 0;
        bool active = false, requested = false, changingCoefficients = false;
    };
    using ChannelState = std::array<BiquadState, MaxEqBands>;

    BiquadCoefficients design(const EqFilter &filter) noexcept {
        ++m_designs;
        return designBiquad(filter, m_rate);
    }
    void beginQuantum() noexcept {
        m_updating = false;
        m_quantumLeft = Quantum;
        const double fadeStep = 1. / std::max(1, m_rampQuanta / 2);
        for (std::size_t i = 0; i < m_used; ++i) {
            auto &section = m_sections[i];
            if (section.changingCoefficients && section.coefficients == IdentityBiquad)
                for (auto &channel : m_states)
                    channel[i] = {};
            section.changingCoefficients = false;
            if (section.active && section.mix == 0)
                section.active = false;
            if (section.requested && !section.active) {
                for (auto &channel : m_states)
                    channel[i] = {};
                section.active = true;
                section.parameters = section.target;
                section.coefficients = design(section.parameters);
            }
            if (!section.active)
                continue;

            const bool sameType = section.requested && section.parameters.type == section.target.type;
            section.endMix = sameType ? std::min(1., section.mix + fadeStep)
                                      : std::max(0., section.mix - fadeStep);
            section.mixStep = (section.endMix - section.mix) / Quantum;
            m_updating |= !sameType || section.mix != 1;
            if (sameType && section.parameters != section.target) {
                const double fraction = 1. / std::max(1, section.ramp--);
                auto &from = section.parameters;
                const auto &to = section.target;
                from.frequencyHz = std::lerp(from.frequencyHz, to.frequencyHz, fraction);
                from.q = std::lerp(from.q, to.q, fraction);
                from.gainDb = std::lerp(from.gainDb, to.gainDb, fraction);
                section.endCoefficients = design(from);
                for (std::size_t k = 0; k < section.coefficients.size(); ++k)
                    section.coefficientStep[k] = (section.endCoefficients[k] - section.coefficients[k]) / Quantum;
                section.changingCoefficients = m_updating = true;
            }
        }
        while (m_used && !m_sections[m_used - 1].active && !m_sections[m_used - 1].requested)
            --m_used;
        if (!m_updating)
            m_quantumLeft = 0;
    }

    std::vector<ChannelState> m_states;
    std::array<Section, MaxEqBands> m_sections{};
    double m_preamp = 1, m_targetPreamp = 1;
    std::size_t m_used = 0, m_preampLeft = 0;
    int m_rate = 0, m_rampQuanta = 1, m_quantumLeft = 0;
    std::uint64_t m_designs = 0;
    bool m_updating = false, m_clippingRisk = false;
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
    template <bool Observe = false>
    double processFrame(std::span<float> frame, float mix) noexcept {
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
        if constexpr (Observe)
            return std::lerp(1., gain, double(mix));
        return 1;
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
    Compressor compressor;
    Crossfeed crossfeed;
    StereoField stereoField;
    ChannelMatrix channelMatrix;
    Convolution convolution;
    std::array<IDspModule *, MaxEffects> modules{&eq, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                                &compressor, &crossfeed, &stereoField, &channelMatrix, &convolution};
    std::uint32_t registered = 0, available = 0;
    int rate = 0;
    std::size_t channels = 0, maxBlock = 0, fadeFrames = 0;
    std::vector<float> wet;
    SettingsMailbox mailbox;
    ImpulseMailbox impulses;
    Snapshot target{};
    std::array<EqBand, EqualizerFrequencies.size()> legacyBands{};
    std::uint64_t lastRead = 0, route = 0, resetEpoch = 0;
    std::size_t rackMix = 0, fadeOutStart = 0, limiterMix = 0, limiterWarmup = 0;
    std::size_t rackLatency = 0;
    bool started = false, limiterRunning = false;
    double headroom = 1, targetHeadroom = 1;
    std::size_t headroomRamp = 0;
    static_assert(std::atomic<float>::is_always_lock_free);
    std::atomic<float> peak{0}, rms{0}, gainReduction{0};
    RackStatus configured;

    static unsigned slot(std::uint64_t route) noexcept { return unsigned(route & 15) - 1; }

    void configureEffects(const EffectCoefficients &values, std::size_t ramp) noexcept {
        compressor.configure(values.compressor, ramp, compressorClippingRisk(values));
        crossfeed.configure(values.crossfeed, ramp, crossfeedClippingRisk(values));
        stereoField.configure(values.stereoField, ramp, stereoFieldClippingRisk(values));
        channelMatrix.configure(values.channelMatrix, ramp);
    }

    bool selectRack() noexcept {
        const PreparedImpulse *impulse;
        if (!impulses.read(target.resetEpoch, impulse))
            return false;
        for (auto old = route; old; old >>= 4)
            modules[slot(old)]->reset();
        route = target.route;
        resetEpoch = target.resetEpoch;
        convolution.attach(impulse, float(target.convolutionMix));
        rackLatency = 0;
        for (auto next = route; next; next >>= 4)
            rackLatency += modules[slot(next)]->latencyFrames();
        eq.configure(target, 0);
        configureEffects(target.effects, 0);
        headroom = targetHeadroom = target.headroom;
        headroomRamp = 0;
        return true;
    }

    std::uint64_t activeRoute() const noexcept {
        std::uint64_t filtered = 0;
        unsigned shift = 0;
        for (auto active = route; active; active >>= 4) {
            const auto id = slot(active);
            if (id > 0 && id < static_cast<unsigned>(RackEffect::Compressor) &&
                !modules[id]->isActive() && !modules[id]->latencyFrames())
                continue;
            filtered |= std::uint64_t(id + 1) << shift;
            shift += 4;
        }
        return filtered;
    }

    void readSettings() noexcept {
        Snapshot next;
        if (mailbox.read(lastRead, next)) {
            if (target.meter && !next.meter) {
                peak.store(0, std::memory_order_relaxed);
                rms.store(0, std::memory_order_relaxed);
            }
            if (started && !fadeOutStart && resetEpoch == next.resetEpoch &&
                route != next.route && activeRoute() == next.route) {
                // Revoked/failed zero-latency nodes already pass their input
                // through. Removing only those slots must not disturb other DSP.
                route = next.route;
                if (!route)
                    rackMix = 0;
            }
            if (started && !fadeOutStart && route == next.route && resetEpoch == next.resetEpoch) {
                configureEffects(next.effects, fadeFrames);
                convolution.setMix(float(next.convolutionMix), fadeFrames);
                if ((target.enabledBands != next.enabledBands || target.filters != next.filters) || target.preamp != next.preamp)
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

    void processRack(std::span<float> pcm, DspObservation *observation) noexcept {
        while (!pcm.empty()) {
            if (!fadeOutStart && (route != target.route || resetEpoch != target.resetEpoch)) {
                if (rackMix)
                    fadeOutStart = rackMix;
                else if (!selectRack())
                    return;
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
                if (observation)
                    observation->headroomEngaged |= headroom < 1 || targetHeadroom < 1;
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
                if (!selectRack())
                    return;
            }
        }
    }

    template <bool Observe>
    double processLimiter(std::span<float> pcm) noexcept {
        double minimumGain = 1;
        if (target.limiter && !limiterRunning) {
            limiterRunning = true;
            limiterWarmup = limiter.latencyFrames();
        }
        if (!limiterRunning)
            return minimumGain;
        if (target.limiter && limiterMix == fadeFrames) {
            if constexpr (Observe) {
                for (std::size_t i = 0; i < pcm.size(); i += channels)
                    minimumGain = std::min(minimumGain, limiter.processFrame<true>(pcm.subspan(i, channels), 1));
            } else {
                limiter.processBlock(pcm, 0, pcm.size() / channels);
            }
            return minimumGain;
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
                break;
            }
            const auto gain = limiter.processFrame<Observe>(pcm.first(channels), float(limiterMix) / float(fadeFrames));
            if constexpr (Observe)
                minimumGain = std::min(minimumGain, gain);
            pcm = pcm.subspan(channels);
        }
        return minimumGain;
    }

    RackStatus activeRack() const noexcept {
        RackStatus status{activeRoute(), 0, float(headroom), limiterRunning};
        for (auto active = status.route; active; active >>= 4) {
            const auto id = slot(active);
            if (modules[id]->hasClippingRisk())
                status.clippingRiskMask |= 1u << id;
            if (id == ConvolutionSlot) {
                status.convolutionTaps = convolution.taps();
                status.convolutionLatencyFrames = convolution.latencyFrames();
            }
        }
        return status;
    }
};

DspChain::DspChain(std::span<IDspModule *const> effects) : d(std::make_unique<Impl>()) {
    if (effects.size() >= static_cast<unsigned>(RackEffect::Compressor))
        throw std::invalid_argument("Too many DSP effects");
    auto end = d->modules.begin() + 1;
    for (auto *effect : effects) {
        if (!effect || std::find(d->modules.begin(), end, effect) != end)
            throw std::invalid_argument("Invalid DSP effect");
        *end++ = effect;
    }
}

DspChain::~DspChain() = default;

void DspChain::prepare(int sampleRate, std::size_t maxBlockSize, std::size_t channels) {
    if (sampleRate <= 0 || !maxBlockSize || !channels || maxBlockSize > d->wet.max_size() / channels)
        throw std::invalid_argument("Invalid DSP format");
    d->rate = sampleRate;
    d->legacyBands = legacyEqBands({}, sampleRate);
    d->maxBlock = maxBlockSize;
    d->channels = channels;
    d->fadeFrames = std::max(1, sampleRate / 50);
    d->wet.resize(maxBlockSize * channels);
    d->registered = d->available = 0;
    for (std::size_t i = 0; i < d->modules.size(); ++i) {
        if (!d->modules[i])
            continue;
        d->registered |= 1u << i;
        d->modules[i]->prepare(sampleRate, maxBlockSize, channels);
        if (d->modules[i]->isAvailable())
            d->available |= 1u << i;
    }
    d->limiter.prepare(sampleRate, maxBlockSize, channels);
    publish({});
    d->mailbox.read(d->lastRead, d->target);
    reset();
}

void DspChain::reset() noexcept {
    for (auto *module : d->modules)
        if (module)
            module->reset();
    d->limiter.reset();
    d->started = d->limiterRunning = false;
    d->route = d->rackMix = d->fadeOutStart = d->rackLatency = d->limiterMix = d->limiterWarmup = 0;
    d->peak.store(0, std::memory_order_relaxed);
    d->rms.store(0, std::memory_order_relaxed);
    d->gainReduction.store(0, std::memory_order_relaxed);
}

std::optional<std::uint64_t> RackSettings::activeRoute(std::uint32_t available) const noexcept {
    auto enabled = enabledEffects & ~ConvolutionEffect;
    if (effects.compressor.enabled)
        enabled |= effectBit(RackEffect::Compressor);
    if (effects.crossfeed.enabled)
        enabled |= effectBit(RackEffect::Crossfeed);
    if (effects.stereoField.enabled)
        enabled |= effectBit(RackEffect::StereoField);
    if (effects.channelMatrix.enabled)
        enabled |= effectBit(RackEffect::ChannelMatrix);
    if (convolution.enabled && convolution.impulse)
        enabled |= ConvolutionEffect;
    enabled &= available;
    std::uint32_t seen = 0;
    std::uint64_t route = 0;
    unsigned shift = 0;
    for (const auto slot : order) {
        if (slot >= order.size() || (seen & (1u << slot)))
            return std::nullopt;
        seen |= 1u << slot;
        if (enabled & (1u << slot)) {
            route |= std::uint64_t(slot + 1) << shift;
            shift += 4;
        }
    }
    return route;
}

bool DspChain::publish(const RackSettings &settings) noexcept {
    if (!d->rate || (settings.enabledEffects & ~d->registered) || !std::isfinite(settings.preampDb) ||
        !validEffects(settings.effects))
        return false;
    Snapshot next{};
    next.effects = effectCoefficients(settings.effects, d->rate);
    if (!std::isfinite(settings.convolution.mix) || settings.convolution.mix < 0 || settings.convolution.mix > 1)
        return false;
    const bool convolutionReady = settings.convolution.enabled && settings.convolution.impulse &&
        impulseFormat(*settings.convolution.impulse).sampleRate == d->rate && (d->available & ConvolutionEffect);
    const auto route = settings.activeRoute(convolutionReady ? d->available : d->available & ~ConvolutionEffect);
    if (!route)
        return false;
    next.route = *route;
    next.limiter = settings.limiterEnabled;
    next.meter = settings.meterEnabled;
    const bool eqOn = (settings.enabledEffects & EqualizerEffect) != 0;
    next.preamp = eqOn ? linearGain(std::clamp(settings.preampDb, -12., 12.)) : 1;
    if (settings.parametricBands && settings.parametricBands->size() > MaxEqBands)
        return false;
    auto legacy = d->legacyBands;
    for (std::size_t i = 0; i < legacy.size(); ++i) {
        if (!std::isfinite(settings.gainsDb[i]))
            return false;
        legacy[i].filter.gainDb = std::clamp(settings.gainsDb[i], -12., 12.);
    }
    const auto bands = settings.parametricBands.value_or(std::span<const EqBand>(legacy));
    if (settings.parametricBands && !std::all_of(bands.begin(), bands.end(), validEqBand))
        return false;
    for (std::size_t i = 0; eqOn && i < bands.size(); ++i) {
        auto filter = bands[i].filter;
        filter.gainDb = std::clamp(filter.gainDb, -12., 12.);
        if (settings.parametricBands)
            filter.frequencyHz = std::min(filter.frequencyHz, maxEqFrequency(d->rate));
        if (bands[i].enabled) {
            next.filters[i] = filter;
            next.enabledBands |= 1ull << i;
        }
    }
    // EQ's automatic headroom remains a user setting. The rear limiter
    // protects the sum of all enabled effects, including makeup gain.
    next.headroom = settings.autoHeadroom && eqOn ? linearGain(eqHeadroomDb(bands)) : 1;
    std::uint32_t risk = 0;
    bool eqRisk = next.preamp > 1;
    for (std::size_t i = 0; eqOn && i < bands.size(); ++i)
        eqRisk |= (next.enabledBands & (1ull << i)) && filterClippingRisk(next.filters[i]);
    if (eqRisk)
        risk |= EqualizerEffect;
    if (compressorClippingRisk(next.effects))
        risk |= effectBit(RackEffect::Compressor);
    if (crossfeedClippingRisk(next.effects))
        risk |= effectBit(RackEffect::Crossfeed);
    if (stereoFieldClippingRisk(next.effects))
        risk |= effectBit(RackEffect::StereoField);
    std::uint32_t activeMask = 0;
    for (auto active = next.route; active; active >>= 4) {
        const auto id = Impl::slot(active);
        activeMask |= 1u << id;
        if (id > 0 && id < static_cast<unsigned>(RackEffect::Compressor) && d->modules[id]->hasClippingRisk())
            risk |= 1u << id;
    }
    const auto impulse = convolutionReady ? settings.convolution.impulse : nullptr;
    if (impulse && settings.convolution.mix > 0 && impulseClippingRisk(*impulse))
        risk |= ConvolutionEffect;
    next.convolutionMix = settings.convolution.mix;
    next.resetEpoch = d->impulses.publish(impulse);
    d->configured = {next.route, risk & activeMask, float(next.headroom), settings.limiterEnabled,
                     impulse ? impulseFormat(*impulse).taps : 0, d->convolution.latencyFrames()};
    d->mailbox.publish(next);
    return true;
}

void DspChain::processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept {
    processBlock(buffer, start, frames, nullptr);
}

void DspChain::processBlock(std::span<float> buffer, std::size_t start, std::size_t frames,
                            DspObservation *observation) noexcept {
    if (!d->channels || !frames || start > buffer.size() / d->channels ||
        frames > buffer.size() / d->channels - start)
        return;
    d->readSettings();
    auto pcm = buffer.subspan(start * d->channels, frames * d->channels);
    float reduction = 0;
    if (isActive()) {
        d->compressor.beginBlock();
        double limiterGain = 1;
        auto remaining = pcm;
        while (!remaining.empty()) {
            const auto block = remaining.first(std::min(remaining.size(), d->wet.size()));
            d->processRack(block, observation);
            if (observation) {
                observation->preLimiterOverload |= std::any_of(block.begin(), block.end(),
                    [](float sample) { return std::abs(sample) > 1; });
                limiterGain = std::min(limiterGain, d->processLimiter<true>(block));
            } else {
                d->processLimiter<false>(block);
            }
            remaining = remaining.subspan(block.size());
        }
        reduction = d->compressor.peakReductionDb();
        if (observation && limiterGain < 1 - 1e-7)
            observation->limiterGainReductionDb = std::max(observation->limiterGainReductionDb,
                float(-20 * std::log10(limiterGain)));
    } else if (observation) {
        observation->preLimiterOverload |= std::any_of(pcm.begin(), pcm.end(),
            [](float sample) { return std::abs(sample) > 1; });
    }
    if (observation) {
        observation->rack = d->activeRack();
        observation->compressorGainReductionDb = std::max(observation->compressorGainReductionDb, reduction);
    }
    if (d->target.meter) {
        LevelStats levels;
        levels.observe(pcm);
        d->peak.store(levels.peak, std::memory_order_relaxed);
        d->rms.store(levels.rms(), std::memory_order_relaxed);
    }
    d->gainReduction.store(reduction, std::memory_order_relaxed);
}

RackStatus DspChain::configuredRack() const noexcept { return d->configured; }

bool DspChain::isActive() const noexcept {
    return d->route || d->target.route || d->limiterRunning || d->target.limiter;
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

std::size_t DspChain::convolutionTailFrames() const noexcept { return d->convolution.tailFrames(); }

float DspChain::peakLevel() const noexcept { return d->peak.load(std::memory_order_relaxed); }

float DspChain::rmsLevel() const noexcept { return d->rms.load(std::memory_order_relaxed); }

float DspChain::gainReductionDb() const noexcept { return d->gainReduction.load(std::memory_order_relaxed); }

std::uint64_t DspChain::eqCoefficientDesigns() const noexcept { return d->eq.designs(); }

} // namespace nekotune::audio
