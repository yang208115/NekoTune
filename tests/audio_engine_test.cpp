#include "audio_engine/apo_preset.h"
#include "audio_engine/audio_output_device.h"
#include "audio_engine/dsp_chain.h"
#include "audio_engine/eq_presets.h"
#include "audio_engine/convolution.h"
#include "audio_engine/ebu_r128.h"
#include "audio_engine/extension_dsp.h"
#include "audio_engine/pull_audio_stream.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <future>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

using namespace nekotune::audio;

namespace {

constexpr int Rate = 48000;
constexpr std::size_t Block = 127;

void check(bool condition, std::string_view reason) {
    if (!condition)
        throw std::runtime_error(std::string(reason));
}

void render(DspChain &chain, std::span<float> pcm, std::size_t channels = 1) {
    for (std::size_t start = 0; start < pcm.size() / channels; start += Block)
        chain.processBlock(pcm, start, std::min(Block, pcm.size() / channels - start));
}

std::vector<float> stereoTone(std::size_t frames, double frequency, double amplitude, double phase = 0) {
    std::vector<float> pcm(frames * 2);
    for (std::size_t i = 0; i < frames; ++i)
        pcm[i * 2] = pcm[i * 2 + 1] = float(amplitude * std::sin(phase + 2 * std::numbers::pi * i * frequency / Rate));
    return pcm;
}

void disabledRackPreservesEveryBit() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    auto pcm = stereoTone(3000, 12000, 1.5);
    pcm[0] = -0.f;
    const auto dry = pcm;
    render(chain, pcm, 2);
    check(!chain.isActive() && chain.latencyFrames() == 0, "a disabled rack has no latency");
    for (std::size_t i = 0; i < pcm.size(); ++i)
        check(std::bit_cast<std::uint32_t>(pcm[i]) == std::bit_cast<std::uint32_t>(dry[i]), "dry sample changed");

    RackSettings settings;
    settings.meterEnabled = true;
    check(chain.publish(settings), "subscribe to the read-only rear meter");
    chain.processBlock(pcm, 0, pcm.size() / 2);
    check(!chain.isActive() && !chain.configuredRack().route && pcm == dry, "observing does not activate DSP");
    check(chain.peakLevel() == 1.5f && std::abs(chain.rmsLevel() - 1.5f / std::numbers::sqrt2) < 1e-6,
          "peak and RMS measure the unchanged signal");

    settings.enabledEffects = EqualizerEffect; // Flat is an enabled effect.
    check(chain.publish(settings), "publish Flat");
    chain.reset();
    render(chain, pcm, 2);
    check(chain.isActive() && pcm == dry, "enabled Flat is neutral");
    check(chain.peakLevel() == 1.5f, "the post-rack meter observes without altering samples");
}

void equalizerKeepsPreampAndAutomaticHeadroom() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings settings;
    settings.enabledEffects = EqualizerEffect;
    settings.preampDb = -3;
    static_assert(EqualizerFrequencies[17] == 1000);
    settings.gainsDb[17] = 9;
    check(chain.publish(settings), "enable EQ with automatic headroom");
    const auto tone = stereoTone(2000, 1000, .1);
    auto pcm = tone;
    render(chain, pcm, 2);
    const auto rms = [](std::span<const float> samples) {
        double sum = 0;
        for (float sample : samples)
            sum += double(sample) * sample;
        return std::sqrt(sum / samples.size());
    };
    const double reference = rms(std::span(tone).subspan(2000));
    const double automatic = 20 * std::log10(rms(std::span(pcm).subspan(2000)) / reference);
    check(std::abs(automatic + 3) < .02, "headroom offsets the highest band boost and keeps preamp");

    settings.autoHeadroom = false;
    check(chain.publish(settings), "disable automatic headroom");
    pcm = tone;
    render(chain, pcm, 2);
    const double manual = 20 * std::log10(rms(std::span(pcm).subspan(2000)) / reference);
    check(std::abs(manual - 6) < .02, "disabling headroom retains the complete EQ gain");
}

void parametricFilterDirections() {
    for (const auto &[type, atLow, atCenter, atHigh] : std::array{
             std::tuple{EqType::Peaking, 0., 6., 0.},
             std::tuple{EqType::LowShelf, 6., 3., 0.},
             std::tuple{EqType::HighShelf, 0., 3., 6.},
             std::tuple{EqType::LowPass, 0., -3., -41.},
             std::tuple{EqType::HighPass, -40., -3., 0.},
             std::tuple{EqType::Notch, 0., -180., 0.}}) {
        EqFilter filter{type, 1000, std::numbers::sqrt2 / 2, 6};
        const auto coefficients = designBiquad(filter, Rate);
        check(std::abs(biquadGainDb(coefficients, 100, Rate) - atLow) < 1,
              "filter bass response matches its type");
        check(std::abs(biquadGainDb(coefficients, 1000, Rate) - atCenter) < .1,
              "filter center response matches its type");
        check(std::abs(biquadGainDb(coefficients, 10000, Rate) - atHigh) < 2,
              "filter treble response matches its type");
    }
}

void smoothParametricSweepsAndSteadyCoefficientBudget() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    std::array bands{EqBand{{EqType::Peaking, 300, 1, 5}, true}};
    RackSettings settings;
    settings.enabledEffects = EqualizerEffect;
    settings.autoHeadroom = false;
    settings.parametricBands = bands;
    check(chain.publish(settings), "publish a parametric EQ");
    auto pcm = stereoTone(Rate / 10, 1000, .1);
    render(chain, pcm, 2);
    const auto steady = chain.eqCoefficientDesigns();
    check(steady == 1, "steady EQ designs each enabled section once");
    for (int repeat = 0; repeat < 8; ++repeat) {
        check(chain.publish(settings), "republish identical parameters");
        render(chain, pcm, 2);
    }
    check(chain.eqCoefficientDesigns() == steady, "steady EQ performs zero coefficient recomputation");

    bands[0].filter.gainDb = -10;
    bands[0].filter.frequencyHz = 3200;
    check(chain.publish(settings), "publish a gain and frequency ramp");
    pcm = stereoTone(Rate / 50, 1000, .1);
    render(chain, pcm, 2);
    const auto ramp = chain.eqCoefficientDesigns() - steady;
    check(ramp > 1 && ramp <= (Rate / 50 + 31) / 32, "coefficients are designed at most once per 32 frames");

    for (int i = 0; i < 950; ++i) {
        auto &band = bands[0];
        band.filter.frequencyHz = 20 * std::pow(1000., (i % 131) / 130.);
        band.filter.gainDb = (i % 25) - 12;
        band.filter.q = .2 + (i % 29) / 2.;
        band.filter.type = EqType((i / 127) % 6);
        band.enabled = (i % 79) != 0;
        check(chain.publish(settings), "publish a fast sweep");
        pcm = stereoTone(13 + i % 53, 997, .08, i * .019);
        render(chain, pcm, 2);
        check(std::ranges::all_of(pcm, [](float x) { return std::isfinite(x); }),
              "fast parameter and type changes keep all samples finite");
    }
    const auto raw = stereoTone(Rate / 10, 997, .1);
    pcm = raw;
    bands[0].enabled = false;
    check(chain.publish(settings), "disable an individual section");
    render(chain, pcm, 2);
    check(std::equal(pcm.begin() + 2 * Rate / 50, pcm.end(), raw.begin() + 2 * Rate / 50),
          "a disabled section settles to unity without disabling the rack");
}

void lowFrequencyAtHighSampleRates() {
    for (int rate : {96000, 192000}) {
        for (const auto type : {EqType::Peaking, EqType::LowShelf}) {
            DspChain chain;
            chain.prepare(rate, Block, 1);
            const std::array bands{EqBand{{type, 20, .7071067811865476, 9}, true}};
            RackSettings rack;
            rack.enabledEffects = EqualizerEffect;
            rack.autoHeadroom = false;
            rack.parametricBands = bands;
            check(chain.publish(rack), "publish a 20 Hz filter at high sample rate");
            std::vector<float> pcm(rate);
            for (int i = 0; i < rate; ++i)
                pcm[i] = float(.1 * std::sin(2 * std::numbers::pi * 20 * i / rate));
            render(chain, pcm);
            double energy = 0;
            for (float sample : std::span(pcm).last(rate / 2)) {
                check(std::isfinite(sample) && std::abs(sample) < .5, "high-rate IIR stays stable at 20 Hz");
                energy += double(sample) * sample;
            }
            const auto gain = 10 * std::log10(energy / (rate * .0025));
            check(std::abs(gain - (type == EqType::Peaking ? 9 : 4.5)) < .04,
                  "high-rate output keeps the expected low-frequency gain");
        }
    }
}

void apoTextRoundTripsAndDiagnoses() {
    const auto imported = parseApoPreset("\xef\xbb\xbf# AutoEQ\r\n"
        "Preamp: -5.125 dB\r\nFilter 1: ON PK Fc 61.25 Hz Gain +4.5 dB Q 0.9 # bass\n"
        "Filter: OFF LS Fc 185 Hz Gain -3 dB\nFilter: ON HSC Fc 10000 Hz Gain -2.25 dB Q 0.8\n"
        "Filter: ON LPQ Fc 15000 Hz Q 0.67\nFilter: ON HP Fc 25 Hz\nFilter: OFF NO Fc 3860 Hz Q 4.25\n"
        "Include: other.txt\nFilter: ON AP Fc 250 Hz Q 1\nFilter: ON PK Fc nan Hz Gain 2 dB Q 1\n"
        "Preamp: -5 dB\nFilter: ON PK Fc 50 Hz Gain 20 dB Q 1\n");
    check(imported.hasPreamp && imported.preset.preampDb == -5.125, "import the APO preamp");
    check(imported.preset.bands.size() == 6 && !imported.preset.bands[1].enabled && !imported.preset.bands[5].enabled,
          "import filter aliases and individual off states");
    check(imported.skipped == 3 && imported.unsupported == 2 && imported.warnings.front().line == 9,
          "invalid and unsupported commands are counted with line numbers");
    const auto roundTrip = parseApoPreset(exportApoPreset(imported.preset));
    check(roundTrip.warnings.empty() && roundTrip.preset == imported.preset,
          "export and re-import every supported filter without changing parameters");
    const auto malformed = parseApoPreset("Graph: x\nFilter: ON PK Fc 40 Hz Gain 1 dB Q\nPreamp: 3 dB junk");
    check(!malformed.hasPreamp && malformed.preset.bands.empty() && malformed.skipped == 2 &&
          malformed.unsupported == 1, "reject missing or trailing fields");
    std::string thirtyTwoBands;
    for (std::size_t i = 0; i < MaxEqBands + 1; ++i)
        thirtyTwoBands += "Filter: ON PK Fc 1000 Hz Gain 1 dB Q 1\n";
    const auto capped = parseApoPreset(thirtyTwoBands);
    check(capped.preset.bands.size() == MaxEqBands && capped.warnings.size() == 1 &&
          capped.warnings.front().reason == ApoWarning::BandLimit,
          "import up to 31 APO filters and flag the 32nd as band_limit");
}

void legacySettingsPromoteWithoutChangingResponse() {
    for (const int rate : {44100, 48000, 192000}) {
        DspChain basic, pro;
        basic.prepare(rate, Block, 2);
        pro.prepare(rate, Block, 2);
        RackSettings settings;
        settings.enabledEffects = EqualizerEffect;
        settings.preampDb = -1.5;
        settings.gainsDb = {2, 3, -1, 4, -5, 0, -2, 4, 1, 5, -3, 2, 1, 0, -2, 3, -1, 4, -4, 2, 1, -2, 3, 5, -1, 2, 0, 1, -3, 4, -2};
        check(basic.publish(settings), "publish 31-band settings");
        const auto migrated = legacyEqBands(settings.gainsDb, rate);
        settings.parametricBands = migrated;
        check(pro.publish(settings), "publish the migrated 31-band settings");
        auto a = stereoTone(5000, 147, .1);
        auto b = a;
        render(basic, a, 2);
        render(pro, b, 2);
        check(a == b, "graphic 31-band EQ and migrated settings produce identical samples");
    }
    {
        const std::array<double, LegacyEqualizerFrequencies.size()> zeros{};
        const auto flatMigrated = migrateLegacyEqGains(zeros);
        check(std::ranges::all_of(flatMigrated, [](double g) { return g == 0.0; }),
              "migrating flat 10-band EQ stays flat");
        const std::array<double, LegacyEqualizerFrequencies.size()> curve{6, 4, 2, 0, -2, 3, 1, -1, 4, -3};
        const auto migrated = migrateLegacyEqGains(curve);
        check(migrated[0] == 6.0 && migrated[1] == 6.0 && migrated[2] == 6.0, "sub-31 Hz bands clamp to lowest legacy gain");
        check(std::abs(migrated[17] - 3.0) < 1e-12, "1000 Hz preserves legacy 1000 Hz gain");
        check(std::abs(migrated[26] - 4.0) < 1e-12, "8000 Hz preserves legacy 8000 Hz gain");
        check(migrated[29] == -3.0 && migrated[30] == -3.0, "16k/20k bands clamp to highest legacy gain");
        check(migrated[18] < 3.0 && migrated[18] > 1.0, "1250 Hz interpolates smoothly between 1 kHz and 2 kHz");
    }
    {
        std::array<double, Legacy24EqualizerFrequencies.size()> curve24{};
        curve24[0] = -4.0;
        curve24[13] = 5.5;
        curve24[23] = 2.5;
        const auto migrated24 = migrateEqGains(Legacy24EqualizerFrequencies, curve24);
        check(migrated24[0] == -4.0 && std::abs(migrated24[17] - 5.5) < 1e-12 && migrated24[30] == 2.5,
              "migrating 24-band EQ preserves 20 Hz, 1000 Hz, and 20 kHz");
    }
    {
        const auto graphic = builtinGraphicEqPresets();
        const auto &parametric = builtinParametricEqPresets();
        check(graphic.size() == 24 && parametric.size() == 6,
              "built-in EQ preset catalog contains 24 graphic/target and 6 parametric presets");
        check(findBuiltinGraphicEqPreset("harman_2018") != nullptr && findBuiltinGraphicEqPreset("anime") != nullptr,
              "built-in graphic presets can be looked up by id");
        DspChain chain;
        chain.prepare(Rate, Block, 2);
        for (const auto &preset : graphic) {
            for (double gain : preset.gains)
                check(std::isfinite(gain) && gain >= -12.0 && gain <= 12.0, "built-in graphic preset gain within range");
            RackSettings rack;
            rack.enabledEffects = EqualizerEffect;
            rack.gainsDb = preset.gains;
            check(chain.publish(rack), "every built-in graphic preset publishes cleanly");
        }
        for (const auto &preset : parametric) {
            check(!preset.bands.empty() && preset.bands.size() <= MaxEqBands, "parametric utility preset has valid size");
            for (const auto &band : preset.bands)
                check(validEqBand(band), "built-in parametric preset band is valid");
            RackSettings rack;
            rack.enabledEffects = EqualizerEffect;
            rack.preampDb = preset.preampDb;
            rack.parametricBands = preset.bands;
            check(chain.publish(rack), "every built-in parametric preset publishes cleanly");
        }
    }
    DspChain chain;
    chain.prepare(32000, Block, 1);
    const std::array bands{EqBand{{EqType::HighShelf, 20000, 1, 4}, true}};
    RackSettings rack;
    rack.enabledEffects = EqualizerEffect;
    rack.parametricBands = bands;
    check(chain.publish(rack), "an otherwise valid saved band may exceed a replacement device's Nyquist");
    std::vector<float> pcm(4096, .01f);
    render(chain, pcm);
    check(std::ranges::all_of(pcm, [](float x) { return std::isfinite(x); }),
          "above-Nyquist centers are adapted safely to the output format");
}

class AffineEffect final : public IDspModule {
  public:
    AffineEffect(float scale, float offset) : m_scale(scale), m_offset(offset) {}
    void prepare(int, std::size_t, std::size_t) override {}
    void reset() noexcept override {}
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override {
        rendered += frames;
        for (float &sample : pcm.subspan(start, frames))
            sample = sample * m_scale + m_offset;
    }
    bool isActive() const noexcept override { return true; }
    bool hasClippingRisk() const noexcept override { return false; }
    std::size_t latencyFrames() const noexcept override { return 0; }
    std::size_t rendered = 0;

  private:
    float m_scale;
    float m_offset;
};

void concurrentReorderKeepsRackCoherent() {
    AffineEffect doubleGain(2, 0), offset(1, .1f);
    const std::array<IDspModule *, 2> effects{&doubleGain, &offset};
    DspChain chain(effects);
    chain.prepare(Rate, Block, 1);
    RackSettings first;
    first.enabledEffects = 7;
    first.preampDb = 6.020599913279624; // +6 dB, exact 2x
    auto second = first;
    std::swap(second.order[1], second.order[2]);
    second.preampDb = 0;
    auto invalid = first;
    invalid.order[1] = 2;
    check(chain.publish(first) && !chain.publish(invalid), "rack permutation validation");

    constexpr float dry = .15f;
    std::array<float, Block> pcm;
    pcm.fill(dry);
    render(chain, pcm);
    check(std::abs(pcm.back() - .7f) < 1e-6f, "the initial settings and effect order are applied");

    std::atomic<bool> written = false;
    std::atomic<bool> publishFailed = false;
    std::jthread control([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (!chain.publish(second) || !chain.publish(first))
                publishFailed = true;
            written = true;
        }
    });
    while (!written)
        std::this_thread::yield();
    float prior = pcm.back();
    for (int block = 0; block < 2500; ++block) {
        pcm.fill(dry);
        render(chain, pcm);
        for (float sample : pcm) {
            check(std::isfinite(sample) && sample >= .13f && sample <= .701f, "reordering produced a peak or torn settings");
            check(std::abs(sample - prior) < .005f, "reordering introduced a discontinuity");
            prior = sample;
        }
        check(doubleGain.rendered == offset.rendered, "an effect was lost or invoked twice in a rack snapshot");
    }
    control.request_stop();
    control.join();
    check(!publishFailed && chain.publish(second), "publish the final snapshot");
    std::vector<float> settled(Rate / 10, dry);
    render(chain, settled);
    check(std::abs(settled.back() - .5f) < 1e-6f, "latest order and preamp settle together");
}

class TailEffect final : public IDspModule {
  public:
    void prepare(int, std::size_t, std::size_t) override {}
    void reset() noexcept override { state = 0; }
    void processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept override {
        rendered += frames;
        for (float &sample : pcm.subspan(start, frames)) {
            sample = state = sample + .99f * state;
        }
    }
    bool isActive() const noexcept override { return true; }
    bool hasClippingRisk() const noexcept override { return true; }
    std::size_t latencyFrames() const noexcept override { return 0; }
    float state = 0;
    std::size_t rendered = 0;
};

void bypassDrainsThenStopsProcessing() {
    TailEffect effect;
    const std::array<IDspModule *, 1> effects{&effect};
    DspChain chain(effects);
    chain.prepare(Rate, Block, 1);
    RackSettings active;
    active.enabledEffects = 2;
    check(chain.publish(active), "enable tail effect");
    std::array<float, 128> impulse{};
    impulse.back() = .5f;
    render(chain, impulse);
    check(chain.hasClippingRisk(), "active rack reports clipping risk");
    check(chain.publish({}), "disable all effects");

    std::vector<float> tail(Rate / 25);
    render(chain, tail);
    check(tail.front() > .49f && tail[200] > 0, "outgoing effect tail fades continuously");
    const auto drained = effect.rendered - impulse.size();
    check(drained >= Rate * .015 && drained <= Rate * .020, "the effect is drained for 15–20 ms");
    check(!chain.isActive() && !chain.hasClippingRisk() && effect.state == 0, "the bypassed rack is inactive");
    check(std::all_of(tail.begin() + drained, tail.end(), [](float x) { return x == 0; }), "tail ends in dry PCM");

    tail.assign(tail.size(), 1.25f);
    chain.processBlock(tail, 2, tail.size() - 4);
    check(effect.rendered == impulse.size() + drained, "bypass skips effect processing entirely");
    check(std::all_of(tail.begin(), tail.end(), [](float x) { return x == 1.25f; }), "bypass preserves dry PCM");
}

void fixedLookaheadAndLimiterBypass() {
    DspChain chain;
    chain.prepare(Rate, Block, 1);
    RackSettings settings;
    settings.limiterEnabled = true;
    check(chain.publish(settings), "enable limiter");
    const auto delay = chain.lookaheadLatencyFrames();
    check(delay >= Rate * .003 && delay <= Rate * .005, "lookahead is 3–5 ms");
    std::vector<float> impulse(delay + 16);
    impulse[2] = .4f;
    chain.processBlock(impulse, 1, impulse.size() - 2);
    check(chain.latencyFrames() == delay && impulse[delay + 2] == .4f, "impulse aligns to reported delay");
    check(std::count_if(impulse.begin(), impulse.end(), [](float x) { return x != 0; }) == 1, "limiter delays once");

    std::vector<float> dc(Rate / 25, .2f);
    render(chain, dc);
    check(chain.publish({}), "disable limiter");
    dc.assign(dc.size(), .2f);
    render(chain, dc);
    check(dc.front() == .2f && dc.back() == .2f, "delay transition preserves constant dry signal");
    check(!chain.isActive() && chain.latencyFrames() == 0, "limiter delay is removed after bypass");
}

void limiterProtectsInterSamplePeaks() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings settings;
    settings.limiterEnabled = true;
    settings.meterEnabled = true;
    check(chain.publish(settings), "enable output guard");
    // An fs/4 sine at 45 degrees has ~0.85 sample peaks and 1.2 true peak.
    auto pcm = stereoTone(Rate / 2, Rate / 4, 1.2, std::numbers::pi / 4);
    const auto before = pcm;
    check(std::ranges::all_of(before, [](float x) { return std::abs(x) < 1; }), "input has no clipped samples");
    DspObservation observation;
    chain.processBlock(pcm, 0, pcm.size() / 2, &observation);
    check(observation.rack.limiterActive && observation.limiterGainReductionDb > 2 && !observation.preLimiterOverload,
          "limiter reports intervention even when only true peaks cross the ceiling");
    const auto mid = pcm.size() / 2;
    check(std::abs(pcm[mid]) * std::numbers::sqrt2 < .97, "inter-sample peak was not attenuated");
    check(std::abs(pcm[mid]) > .55, "limiter did not collapse signal amplitude");
    check(chain.peakLevel() > .55 && chain.peakLevel() < .69, "meter is downstream of protection");

    // A full-scale transient on one channel must trigger linked attenuation
    // of the quieter channel before the peak reaches the output.
    chain.reset();
    const auto delay = chain.lookaheadLatencyFrames();
    std::vector<float> transient(8 * delay, .25f);
    transient[4 * delay] = 3;
    render(chain, transient, 2);
    const auto peak = 4 * delay + 2 * delay;
    check(std::abs(transient[peak]) < 1 && transient[peak + 1] < .1f, "lookahead gain is linked across channels");
    check(transient[peak - 10] < .15f && transient[2 * delay] == .25f, "attenuation starts ahead of the transient");
    EbuR128 output;
    check(output.push(transient), "measure limited transient");
    output.finish();
    check(output.truePeak() < 1, "limited transient reconstructs below full scale");
}

std::vector<float> stereoConstant(std::size_t frames, float left, float right) {
    std::vector<float> pcm(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        pcm[i * 2] = left;
        pcm[i * 2 + 1] = right;
    }
    return pcm;
}

void compressorCurveEnvelopeAndLinking() {
    RackSettings rack;
    rack.autoHeadroom = false;
    auto &compressor = rack.effects.compressor;
    compressor = {true, -20, 4, .1, 5, 0, 0, 1};
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    check(chain.publish(rack), "publish linked compression");

    const float loud = float(std::pow(10., -8. / 20));
    auto attack = stereoConstant(1, loud, loud / 4);
    render(chain, attack, 2);
    check(chain.gainReductionDb() > 0 && chain.gainReductionDb() < 9, "attack rises toward the target");
    auto loudBlock = stereoConstant(Rate / 5, loud, loud / 4);
    render(chain, loudBlock, 2);
    const double wantedGain = std::pow(10., -9. / 20);
    check(std::abs(loudBlock[loudBlock.size() - 2] / loud - wantedGain) < 1e-5 &&
              std::abs(loudBlock.back() / (loud / 4) - wantedGain) < 1e-5,
          "4:1 compression reduces 12 dB over threshold by 9 dB on both sides");
    check(std::abs(chain.gainReductionDb() - 9) < 1e-4, "meter reports positive peak gain reduction");

    auto quiet = stereoConstant(1, .01f, 0);
    render(chain, quiet, 2);
    check(chain.gainReductionDb() > 8, "release retains the previous reduction");
    quiet = stereoConstant(Rate / 5, .01f, 0);
    render(chain, quiet, 2);
    check(chain.gainReductionDb() < 1e-5 && quiet[quiet.size() - 2] == .01f, "below threshold unity after release");

    compressor.kneeDb = 8;
    compressor.mix = .5;
    compressor.makeupDb = 6;
    check(chain.publish(rack), "publish soft knee and parallel path");
    auto knee = stereoConstant(Rate / 5, .1f, .025f);
    render(chain, knee, 2);
    const double kneeReduction = .75;
    const double kneeGain = .5 + .5 * std::pow(10., (6 - kneeReduction) / 20);
    check(std::abs(chain.gainReductionDb() - kneeReduction) < 1e-5, "knee is quadratic and meter excludes makeup and mix");
    check(std::abs(knee.back() - .025 * kneeGain) < 1e-6, "makeup affects only the wet half of the compressor");
}

void stereoFieldPreservesOrthogonalComponents() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    rack.autoHeadroom = false;
    auto &field = rack.effects.stereoField;
    field.enabled = true;
    auto pcm = stereoConstant(257, .7f, -.3f);
    const auto unchanged = pcm;
    check(chain.publish(rack), "enable unity stereo field");
    render(chain, pcm, 2);
    check(pcm == unchanged, "M/S encode and decode at width 1 restore input exactly");

    field.width = 0;
    field.midDb = 6.020599913279624;
    field.sideDb = -6.020599913279624;
    check(chain.publish(rack), "collapse stereo and raise mid");
    pcm = stereoConstant(Rate / 20, .7f, -.3f);
    render(chain, pcm, 2);
    check(std::abs(pcm[pcm.size() - 2] - .4f) < 1e-6 && pcm.back() == pcm[pcm.size() - 2],
          "zero width leaves only independently amplified mid");
    field.width = 2;
    check(chain.publish(rack), "restore side using width");
    pcm = stereoConstant(Rate / 20, .5f, -.5f);
    render(chain, pcm, 2);
    check(std::abs(pcm.back() + .5f) < 1e-6 && std::abs(pcm[pcm.size() - 2] - .5f) < 1e-6,
          "anti-phase input is orthogonal to mid and width scales side gain");
}

void crossfeedLowPassSideAndChannelBlend() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    rack.effects.crossfeed = {true, 1, 700};
    check(chain.publish(rack), "enable crossfeed");
    const auto difference = [&](double frequency) {
        chain.reset();
        auto tone = stereoTone(Rate / 5, frequency, .5);
        const auto mono = tone;
        for (std::size_t i = 1; i < tone.size(); i += 2)
            tone[i] = 0;
        render(chain, tone, 2);
        double sideEnergy = 0, rightEnergy = 0;
        for (std::size_t i = tone.size() / 2; i < tone.size(); i += 2) {
            check(std::abs(tone[i] + tone[i + 1] - mono[i]) < 1e-6, "crossfeed preserves the mid component");
            sideEnergy += std::pow(tone[i] - tone[i + 1], 2);
            rightEnergy += tone[i + 1] * tone[i + 1];
        }
        return std::pair{sideEnergy, rightEnergy};
    };
    const auto low = difference(70), high = difference(7000);
    check(high.first < low.first * .03 && high.second > low.second * 20,
          "first-order side low-pass reduces high side energy and feeds the opposite channel");
    chain.reset();
    auto mono = stereoConstant(32, .4f, .4f);
    const auto before = mono;
    render(chain, mono, 2);
    check(mono == before, "crossfeed leaves centered material alone from reset");
}

void channelMatrixRoutesAndCombines() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    auto &matrix = rack.effects.channelMatrix;
    const std::array examples{
        std::tuple{ChannelMatrixSettings{.enabled = true, .mono = true}, .25f, .25f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .swap = true}, -.25f, .75f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .muteLeft = true}, 0.f, -.25f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .muteRight = true}, .75f, 0.f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .invertLeft = true}, -.75f, -.25f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .invertRight = true}, .75f, .25f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .swap = true, .muteLeft = true, .invertRight = true}, 0.f, -.75f},
        std::tuple{ChannelMatrixSettings{.enabled = true, .mono = true, .invertLeft = true}, -.25f, .25f}
    };
    for (const auto &[settings, left, right] : examples) {
        matrix = settings;
        check(chain.publish(rack), "publish matrix route");
        chain.reset();
        std::array pcm{.75f, -.25f};
        render(chain, pcm, 2);
        check(pcm[0] == left && pcm[1] == right, "matrix produces the expected output channels");
    }
}

void builtinsSmoothChangesReorderAndProtectOutput() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    rack.autoHeadroom = false;
    rack.effects.compressor = {true, -30, 4, .1, 5, 0, 0, 1};
    rack.effects.channelMatrix = {.enabled = true, .muteLeft = true};
    check(chain.publish(rack), "enable compressor before matrix");
    auto pcm = stereoConstant(Rate / 10, .8f, .08f);
    render(chain, pcm, 2);
    const float rightWithPeak = pcm.back();
    float previousLeft = pcm[pcm.size() - 2], previousRight = pcm.back();
    const auto renderTransition = [&](std::size_t frames) {
        auto transition = stereoConstant(frames, .8f, .08f);
        render(chain, transition, 2);
        for (std::size_t i = 0; i < transition.size(); i += 2) {
            check(std::isfinite(transition[i]) && std::isfinite(transition[i + 1]), "no nonfinite signal after updates");
            check(std::abs(transition[i] - previousLeft) < .03 && std::abs(transition[i + 1] - previousRight) < .03,
                  "switching, changing parameters and reordering remain continuous");
            previousLeft = transition[i];
            previousRight = transition[i + 1];
        }
    };
    std::swap(rack.order[static_cast<unsigned>(RackEffect::Compressor)], rack.order[static_cast<unsigned>(RackEffect::ChannelMatrix)]);
    check(chain.publish(rack), "put matrix before compressor");
    renderTransition(Rate / 10);
    check(previousRight > rightWithPeak * 3 && previousLeft == 0, "order changes the linked detector input");

    rack.effects.crossfeed.enabled = rack.effects.stereoField.enabled = true;
    check(chain.publish(rack), "enable spatial effects");
    renderTransition(Rate / 10);
    for (int i = 0; i < 32; ++i) {
        rack.effects.stereoField.width = i % 2 ? 0 : 2;
        rack.effects.stereoField.midDb = i % 2 ? -12 : 3;
        rack.effects.crossfeed.cutoffHz = i % 2 ? 20 : 20000;
        rack.effects.crossfeed.amount = i % 2;
        rack.effects.channelMatrix.invertRight = i % 2;
        rack.effects.compressor.thresholdDb = i % 2 ? -40 : -10;
        check(chain.publish(rack), "publish all parameters together");
        renderTransition(224);
    }
    check(chain.publish({}), "turn off all built-ins");
    renderTransition(Rate / 10);
    check(previousLeft == .8f && previousRight == .08f && chain.gainReductionDb() == 0 && !chain.isActive(),
          "the dry path is exact and compressor telemetry clears after disable");

    RackSettings protectedRack;
    protectedRack.autoHeadroom = false;
    protectedRack.limiterEnabled = true;
    protectedRack.effects.stereoField = {true, 1, 12, 0};
    chain.prepare(Rate, Block, 2);
    check(chain.publish(protectedRack), "run gain effects upstream of fixed protection");
    auto loud = stereoTone(Rate / 4, 997, .8);
    render(chain, loud, 2);
    EbuR128 measurement;
    check(measurement.push(loud), "measure output True Peak");
    measurement.finish();
    check(measurement.truePeak() > .7 && measurement.truePeak() < 1,
          "the rear limiter contains the boosted signal");
    protectedRack.effects.crossfeed.amount = std::numeric_limits<double>::infinity();
    check(!chain.publish(protectedRack), "reject nonfinite parameters before publication");
}

void ringWraparoundAndGenerationIsolation() {
    SpscPcmRing ring;
    ring.prepare(4, 2);
    ring.reset(17);
    std::array<float, 8> input{1, -1, 2, -2, 3, -3, 4, -4};
    std::array<float, 8> output{};
    check(ring.readOrSilence(output, 17) == 0 && ring.underrunFrames() == 4, "empty ring fills with zero");
    check(ring.write(input, 17) == 4 && ring.writableFrames() == 0, "ring holds its full advertised capacity");
    check(ring.write(input, 17) == 0, "full ring keeps unread PCM");
    check(ring.read(std::span(output).first(6), 17) == 3 &&
              std::equal(output.begin(), output.begin() + 6, input.begin()),
          "stereo frames stay ordered");
    check(ring.write(input, 17) == 3 && ring.read(output, 17) == 4, "block copy wraps at capacity");
    const std::array<float, 8> wrapped{4, -4, 1, -1, 2, -2, 3, -3};
    check(output == wrapped, "wrapped read contains the remaining frame then new data");

    check(ring.write(input, 17) == 4, "queue old generation PCM");
    ring.beginGeneration(18);
    check(ring.queuedFrames() == 0 && ring.write(input, 17) == 0, "writer rejects stale generation");
    check(ring.readOrSilence(output, 17) == 0 &&
              std::all_of(output.begin(), output.end(), [](float sample) { return sample == 0; }),
          "reader silences discarded generation and releases its storage");
    check(ring.write(input, 18) == 4 && ring.read(output, 17) == 0 && ring.read(output, 18) == 4 && output == input,
          "stale reader skips old storage and leaves current audio intact");
    ring.reset(19);
    check(ring.underrunFrames() == 0 && ring.queuedFrames() == 0 && ring.writableFrames() == 4,
          "quiescent reset clears indices and counters");
}

void ringConcurrentBlockTransfer() {
    SpscPcmRing ring;
    ring.prepare(251, 2);
    ring.reset(42);
    constexpr int total = 200000;
    std::jthread producer([&](std::stop_token stop) {
        std::array<float, 37 * 2> block{};
        int frame = 0;
        while (frame < total && !stop.stop_requested()) {
            const int batch = std::min(37, total - frame);
            for (int i = 0; i < batch; ++i) {
                block[i * 2] = float(frame + i + 1);
                block[i * 2 + 1] = -block[i * 2];
            }
            const auto count = ring.write(std::span(block).first(batch * 2), 42);
            frame += int(count);
            if (!count)
                std::this_thread::yield();
        }
    });
    std::array<float, 53 * 2> block{};
    int frame = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (frame < total && std::chrono::steady_clock::now() < deadline) {
        const auto count = ring.read(block, 42);
        for (std::size_t i = 0; i < count; ++i, ++frame)
            check(block[i * 2] == float(frame + 1) && block[i * 2 + 1] == -block[i * 2],
                  "concurrent wrap preserves order and channel pairing");
        if (!count)
            std::this_thread::yield();
    }
    check(frame == total, "concurrent ring transfer completed");
    producer.join();
    check(ring.queuedFrames() == 0 && ring.writableFrames() == 251, "concurrent transfer returns full capacity");
}

void ringConcurrentGenerationChanges() {
    SpscPcmRing ring;
    ring.prepare(24, 1);
    std::atomic<std::uint64_t> generation{0};
    constexpr std::uint64_t last = 1500;
    std::jthread producer([&](std::stop_token stop) {
        std::array<float, 24> block{};
        for (std::uint64_t current = 1; current <= last && !stop.stop_requested(); ++current) {
            ring.beginGeneration(current);
            generation.store(current, std::memory_order_release);
            block.fill(float(current));
            ring.write(block, current);
            std::this_thread::yield();
        }
        while (!stop.stop_requested() && !ring.write(block, last))
            std::this_thread::yield();
    });
    std::array<float, 11> block{};
    bool observedLast = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!observedLast && std::chrono::steady_clock::now() < deadline) {
        const auto current = generation.load(std::memory_order_acquire);
        const auto count = ring.readOrSilence(block, current);
        check(std::all_of(block.begin(), block.begin() + count, [current](float value) {
                  return value == float(current);
              }), "a read cannot mix published generations");
        check(std::all_of(block.begin() + count, block.end(), [](float value) { return value == 0; }),
              "discarded samples are silenced");
        observedLast = current == last && count != 0;
    }
    check(observedLast, "latest generation eventually plays");
}

class ManualOutput final : public IAudioOutputDevice {
  public:
    OutputDeviceFormat open(const OutputDeviceConfig &config, OutputCallbacks callbacks) override {
        m_callbacks = callbacks;
        return {config.sampleRate, config.sampleRate, 7, true};
    }
    bool start() override {
        m_started = m_callbacks.pull != nullptr;
        return m_started;
    }
    void close() noexcept override {
        m_started = false;
        m_callbacks = {};
    }
    void request(std::span<float> samples) {
        check(m_started, "manual device active");
        m_callbacks.pull(m_callbacks.context, samples);
    }

  private:
    OutputCallbacks m_callbacks;
    bool m_started = false;
};

void pullPlaybackClockAndDrain() {
    PullAudioStream stream;
    ManualOutput device;
    constexpr std::uint64_t generation = 22;
    const auto format = device.open({{}, {}, Rate, true}, {&stream, [](void *self, std::span<float> output) noexcept {
        static_cast<PullAudioStream *>(self)->pull(output);
    }});
    stream.prepare(format.sampleRate, 61, format.latencyFrames, generation, {});
    check(device.start(), "start the simulated callback device");
    stream.setPlaying(true);

    std::array<float, 16> first{}, second{}, output{};
    first.fill(.25f);
    second.fill(-.5f);
    check(stream.write(std::span(first).first(6), generation) == 3, "submit initial PCM");
    device.request(output);
    check(stream.underrunFrames() == 5 && stream.audibleFrames() == 1 &&
              output[4] == .25f && output[5] == .25f && output[6] == 0,
          "pull outputs available PCM, zero-fills underrun and subtracts the device queue");
    device.request(output);
    check(stream.audibleFrames() == 3 && !stream.inputEnded() && !stream.drained(),
          "starvation ages queued audio but does not end or advance through silence");
    check(stream.write(second, generation) == 8, "queue recovered PCM");
    stream.finishInput(generation - 1);
    check(!stream.inputEnded(), "stale EOF ignored after reset");
    stream.finishInput(generation);
    check(stream.inputEnded() && !stream.drained() && stream.write(first, generation) == 0, "EOF seals input only");

    stream.setPlaying(false);
    device.request(output);
    check(stream.queuedFrames() == 8 && !stream.drained(), "pause keeps pending source audio");
    stream.setPlaying(true);
    device.request(output);
    check(output == second && stream.audibleFrames() == 4 && !stream.drained(),
          "recovered data plays after pause, before hardware drain");
    device.request(std::span(output).first(12));
    check(!stream.drained() && stream.audibleFrames() == 10, "last device frame remains pending");
    device.request(std::span(output).first(2));
    check(stream.drained() && stream.audibleFrames() == 11 && output[0] == 0, "end only after the final frame ages");
    device.close();
}

std::vector<std::byte> impulseWave(std::span<const double> samples, unsigned channels = 1, unsigned bits = 32,
                                   bool floating = true, int rate = Rate, bool extensible = false) {
    std::vector<std::byte> bytes;
    const auto tag = [&](std::string_view value) {
        for (char c : value)
            bytes.push_back(std::byte(c));
    };
    const auto le = [&](std::uint64_t value, unsigned count) {
        for (unsigned i = 0; i < count; ++i)
            bytes.push_back(std::byte((value >> (8 * i)) & 255));
    };
    const auto formatSize = extensible ? 40u : 16u;
    const auto width = bits / 8;
    const auto dataSize = samples.size() * width;
    tag("RIFF"); le(4 + 8 + formatSize + 8 + dataSize + (dataSize & 1), 4); tag("WAVE");
    tag("fmt "); le(formatSize, 4); le(extensible ? 0xfffe : floating ? 3 : 1, 2);
    le(channels, 2); le(rate, 4); le(rate * channels * width, 4); le(channels * width, 2); le(bits, 2);
    if (extensible) {
        le(22, 2); le(bits, 2); le(0, 4);
        le(floating ? 3 : 1, 4); le(0x00100000, 4); le(0xaa000080, 4); le(0x719b3800, 4);
    }
    tag("data"); le(dataSize, 4);
    for (double sample : samples) {
        if (floating)
            le(bits == 64 ? std::bit_cast<std::uint64_t>(sample) : std::bit_cast<std::uint32_t>(float(sample)), width);
        else
            le(std::uint64_t(std::int64_t(std::ldexp(sample, int(bits) - 1))), width);
    }
    if (dataSize & 1)
        le(0, 1);
    return bytes;
}

void convolutionImpulseLatencyAndWaveFormats() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    rack.convolution.enabled = true;
    const auto unit = prepareImpulse(impulseWave(std::array{1.}), Rate, false, 0);
    check(bool(unit.impulse), "prepare a unit pulse");
    rack.convolution.impulse = unit.impulse;
    check(chain.publish(rack), "enable convolution");
    auto pcm = stereoTone(255, 1137, .3);
    const auto dry = pcm;
    render(chain, pcm, 2);
    check(pcm == dry && chain.latencyFrames() == 0 && chain.convolutionTailFrames() == 0,
          "unit IR reproduces each sample without latency");

    std::array<double, 789> delayed{};
    delayed.back() = 1;
    const auto shifted = prepareImpulse(impulseWave(delayed), Rate, false, 0);
    check(bool(shifted.impulse), "prepare a delayed unit pulse");
    rack.convolution.impulse = shifted.impulse;
    check(chain.publish(rack), "replace with delayed IR");
    chain.reset();
    auto signal = std::vector<float>(2150 * 2, 0);
    std::copy(dry.begin(), dry.end(), signal.begin());
    render(chain, signal, 2);
    for (std::size_t i = 0; i < signal.size(); ++i) {
        const std::size_t delay = (delayed.size() - 1) * 2;
        const float expected = i >= delay && i - delay < dry.size() ? dry[i - delay] : 0;
        check(std::abs(signal[i] - expected) < 2e-7f, "delayed impulse preserves waveform and encoded delay");
    }
    check(chain.latencyFrames() == 0 && chain.convolutionTailFrames() == delayed.size() - 1,
          "encoded IR delay is included in the tail");

    // These values are exactly representable in all five supported encodings.
    Convolution module;
    module.prepare(Rate, Block, 2);
    for (const auto &[bits, floating] : {std::pair{16u, false}, {24u, false}, {32u, false}, {32u, true}, {64u, true}}) {
        for (bool extensible : {false, true}) {
            const auto wave = impulseWave(std::array{-.25}, 1, bits, floating, Rate, extensible);
            const auto ir = prepareImpulse(wave, Rate, false, 0);
            check(bool(ir.impulse), "accept PCM, IEEE Float and extensible WAV");
            module.attach(ir.impulse.get(), 1);
            std::array<float, 2> frame{.5f, -.5f};
            module.processBlock(frame, 0, 1);
            check(frame == std::array{-.125f, .125f}, "decode the exact signed waveform");
        }
    }
    const auto trimmed = prepareImpulse(impulseWave(std::array{.25}), Rate, true, -6);
    module.attach(trimmed.impulse.get(), .5f);
    std::array<float, 2> frame{.5f, .25f};
    module.processBlock(frame, 0, 1);
    check(std::abs(frame[0] - .25 * (1 + std::pow(10., -.3))) < 1e-7, "normalize then apply trim and wet mix");

    std::array<double, 2205> source{};
    source[441] = .5;
    const auto resampled = prepareImpulse(impulseWave(source, 1, 32, true, 44100), Rate, false, 0);
    check(resampled.impulse && impulseFormat(*resampled.impulse).taps == 2400 &&
          impulseFormat(*resampled.impulse).sampleRate == Rate, "IR converted to playback rate");
    module.attach(resampled.impulse.get(), 1);
    std::vector<float> pulse(2400 * 2, 0);
    pulse.front() = 1;
    module.processBlock(pulse, 0, 2400);
    const auto maximum = std::max_element(pulse.begin(), pulse.end());
    check(std::distance(pulse.begin(), maximum) == 960, "resampling preserves a 10 ms arrival");
}

void convolutionMatchesReferenceForAllLayouts() {
    constexpr std::size_t samples = 1550, taps = 1103;
    for (const auto paths : {1u, 2u, 4u}) {
        std::vector<double> kernel(taps * paths);
        for (std::size_t i = 0; i < taps; ++i)
            for (unsigned p = 0; p < paths; ++p)
                kernel[i * paths + p] = .01 * std::cos(double(i * (p + 2)) * .293) * std::exp(-double(i) / 480);
        const auto ir = prepareImpulse(impulseWave(kernel, paths), Rate, false, 0);
        check(bool(ir.impulse), "prepare multi-partition IR");
        std::vector<float> pcm((samples + taps - 1) * 2);
        for (std::size_t i = 0; i < samples; ++i) {
            pcm[i * 2] = .3f * std::sin(i * .17);
            pcm[i * 2 + 1] = .2f * std::cos(i * .707);
        }
        const auto input = pcm;
        Convolution module;
        module.prepare(Rate, Block, 2);
        module.attach(ir.impulse.get(), 1);
        for (std::size_t i = 0; i < pcm.size() / 2;) {
            const auto count = std::min(pcm.size() / 2 - i, 1 + (i * 73 + 11) % 317);
            module.processBlock(pcm, i, count);
            i += count;
        }
        for (std::size_t i = 0; i < pcm.size() / 2; ++i) {
            double left = 0, right = 0;
            for (std::size_t k = 0; k < taps && k <= i; ++k) {
                const float l = input[(i - k) * 2], r = input[(i - k) * 2 + 1];
                const auto *h = kernel.data() + k * paths;
                left += l * h[0] + (paths == 4 ? r * h[2] : 0);
                right += r * h[paths - 1] + (paths == 4 ? l * h[1] : 0);
            }
            check(std::abs(left - pcm[2 * i]) < 2e-6 && std::abs(right - pcm[2 * i + 1]) < 2e-6,
                  "frequency partitions agree with the linear reference across block boundaries");
        }
    }
}

void convolutionRejectsInvalidImpulseFiles() {
    const auto valid = impulseWave(std::array{.5, .25});
    for (std::size_t bytes = 0; bytes < valid.size(); ++bytes) {
        const auto result = prepareImpulse(std::span(valid).first(bytes), Rate, false, 0);
        check(!result.impulse && result.error == ImpulseError::InvalidWave, "reject every truncation");
    }
    auto bad = valid;
    bad[32] = std::byte{2}; // blockAlign
    check(prepareImpulse(bad, Rate, false, 0).error == ImpulseError::InvalidWave, "reject inconsistent block alignment");
    bad = valid;
    bad[0] = std::byte{'X'};
    check(prepareImpulse(bad, Rate, false, 0).error == ImpulseError::InvalidWave, "reject a non-WAV signature");
    bad = impulseWave(std::array{std::numeric_limits<double>::quiet_NaN()}, 1, 64);
    check(prepareImpulse(bad, Rate, true, 0).error == ImpulseError::NonFinite, "reject NaN before normalization");
    bad = impulseWave(std::array{std::numeric_limits<double>::infinity()});
    check(prepareImpulse(bad, Rate, false, 0).error == ImpulseError::NonFinite, "reject IEEE infinity");
    bad = impulseWave(std::array{.5, .5, .5}, 3);
    check(prepareImpulse(bad, Rate, false, 0).error == ImpulseError::UnsupportedWave, "reject unsupported channel layout");
    const auto longImpulse = impulseWave(std::vector<double>(MaxImpulseTaps + 1, .5));
    check(prepareImpulse(longImpulse, Rate, false, 0).error == ImpulseError::TooLong, "reject too many source taps");
    const auto tooLong = impulseWave(std::vector<double>(8000 * MaxImpulseSeconds + 1, .25), 1, 32, true, 8000);
    check(prepareImpulse(tooLong, 8000, false, 0).error == ImpulseError::TooLong, "reject too many seconds at a low rate");
    const auto upsampled = impulseWave(std::vector<double>(MaxImpulseTaps / 2 + 1, .5));
    check(prepareImpulse(upsampled, 96000, false, 0).error == ImpulseError::TooLong, "enforce the post-SRC tap cap");
    std::stop_source stop;
    stop.request_stop();
    check(prepareImpulse(valid, Rate, false, 0, stop.get_token()).error == ImpulseError::Cancelled,
          "cancel before touching the WAV data");
}

void convolutionPublishesFromBackgroundWithoutRenderThreadReclamation() {
    auto prepared = std::async(std::launch::async, [] {
        std::vector<std::shared_ptr<const PreparedImpulse>> impulses;
        for (double gain : {.25, .5, .75}) {
            auto result = prepareImpulse(impulseWave(std::array{gain}), Rate, false, 0);
            check(bool(result.impulse), "background preparation succeeds");
            impulses.push_back(std::move(result.impulse));
        }
        return impulses;
    });
    const auto impulses = prepared.get();
    const auto controller = std::this_thread::get_id();
    std::atomic<bool> wrongThread = false;
    std::atomic<int> reclaimed = 0;
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings rack;
    const auto publish = [&](const std::shared_ptr<const PreparedImpulse> &value) {
        rack.convolution.impulse = {value.get(), [&reclaimed, &wrongThread, controller, value](const PreparedImpulse *) {
            if (std::this_thread::get_id() != controller)
                wrongThread.store(true);
            ++reclaimed;
        }};
        rack.convolution.enabled = true;
        check(chain.publish(rack), "publish impulse at runtime");
    };
    publish(impulses.front());
    std::atomic<bool> running = true, started = false, invalid = false;
    std::jthread renderThread([&](std::stop_token stop) {
        std::array<float, Block * 2> frame;
        while (running.load() && !stop.stop_requested()) {
            frame.fill(.25f);
            chain.processBlock(frame, 0, Block);
            started.store(true);
            for (float sample : frame)
                if (!std::isfinite(sample) || sample < .06249f || sample > .25001f)
                    invalid.store(true);
        }
    });
    while (!started.load())
        std::this_thread::yield();
    for (unsigned i = 0; i < 250; ++i) {
        publish(impulses[(i + 1) % impulses.size()]);
        if (i % 3 == 0)
            std::this_thread::yield();
    }
    running.store(false);
    renderThread.join();
    check(!invalid.load() && !wrongThread.load() && reclaimed.load() > 240,
          "rapid publication stays bounded and releases prepared state on the control thread");
    std::vector<float> settle(Rate / 10 * 2, .25f);
    render(chain, settle, 2);
    check(std::abs(settle.back() - .25f * .5f) < 1e-7, "latest prepared impulse eventually wins");

    // Release the final read and exchange slots while the counters are alive.
    rack.convolution = {};
    check(chain.publish(rack), "clear prepared impulse");
    render(chain, settle, 2);
    rack.enabledEffects = EqualizerEffect;
    rack.convolution = {impulses.front(), true, 1};
    check(chain.publish(rack), "enable two reorderable modules");
    render(chain, settle, 2);
    std::swap(rack.order.front(), rack.order.back());
    check(chain.publish(rack), "hot reorder convolution");
    DspObservation observation;
    chain.processBlock(settle, 0, settle.size() / 2, &observation);
    check(observation.rack.route == chain.configuredRack().route && (observation.rack.route & 15) == 13,
          "convolution follows the new rack order after crossfade");
}

void convolutionTailDrainsThroughPullStream() {
    std::array<double, 401> kernel{};
    kernel.back() = .5;
    auto impulse = prepareImpulse(impulseWave(kernel), Rate, false, 0);
    RackSettings rack;
    rack.convolution = {impulse.impulse, true, 1};
    PullAudioStream stream;
    check(stream.prepare(Rate, 16, 12, 1, rack), "prepare stream with zero algorithmic IR latency");
    stream.setPlaying(true);
    const std::array<float, 2> input{.25f, -.25f};
    check(stream.write(input, 1) == 1, "queue end pulse");
    stream.finishInput(1);
    std::array<float, 900> output{};
    stream.pull(output);
    check(std::abs(output[800] - .125f) < 1e-7f && std::abs(output[801] + .125f) < 1e-7f, "render the IR tail beyond input EOF");
    check(stream.drained() && stream.audibleFrames() == kernel.size() && stream.dspLatency() == 0,
          "drain waits for the IR tail and hardware buffering");
}

void pullSignalTelemetryObservesOutputAndClearsOnUnsubscribe() {
    PullAudioStream stream;
    std::array<float, 8> pcm{1.5f, -.5f, -.5f, .5f, .5f, .5f, -1.f, 1.f};
    std::array<float, 8> output{};
    check(stream.prepare(Rate, 16, 0, 1, {}), "prepare the dry output");
    stream.setPlaying(true);
    const auto pull = [&] {
        check(stream.write(pcm, 1) == 4 && stream.pull(output), "render the test PCM");
    };
    pull();
    check(!stream.takeTelemetry() && output == pcm, "no sampling without a subscriber");

    stream.setTelemetryEnabled(true);
    pull();
    const auto overload = stream.takeTelemetry();
    check(overload && overload->peak == 1.5f && overload->clipped && overload->dsp.preLimiterOverload &&
          !overload->dsp.rack.route && output == pcm, "dry output and full-scale overload are reported unchanged");
    check(std::abs(overload->rms - std::sqrt(5.5 / 8)) < 1e-6, "RMS includes both channels");
    stream.setVolume(.5);
    pull();
    const auto attenuated = stream.takeTelemetry();
    check(attenuated && attenuated->peak == .75f && !attenuated->clipped && attenuated->dsp.preLimiterOverload,
          "output meter sees volume while upstream risk remains visible");

    pull();
    stream.setTelemetryEnabled(false);
    pull();
    check(!stream.takeTelemetry(), "unsubscribe discards pending stats and stops sampling");
    stream.setTelemetryEnabled(true);
    check(!stream.takeTelemetry(), "a new subscriber receives no old samples");
    pull();
    stream.setPlaying(false);
    check(!stream.takeTelemetry(), "pause clears levels before another callback");
}

void protectionAndCompressorTelemetry() {
    DspChain chain;
    chain.prepare(Rate, Block, 2);
    RackSettings settings;
    settings.enabledEffects = EqualizerEffect;
    settings.gainsDb[17] = 6;
    settings.effects.compressor = {true, -24, 2, .1, 100, 0, 6, .25};
    settings.limiterEnabled = true;
    check(chain.publish(settings), "publish EQ, compression and limiting");
    auto pcm = stereoTone(Rate / 4, 1000, 3);
    DspObservation observation;
    chain.processBlock(pcm, 0, pcm.size() / 2, &observation);
    check(observation.rack == chain.configuredRack(), "rendered and configured order, risk and rear stages agree");
    const auto expectedRisk = EqualizerEffect | effectBit(RackEffect::Compressor);
    check(observation.rack.clippingRiskMask == expectedRisk, "risk reported per boosting module");
    check(observation.headroomEngaged && observation.rack.headroomGain < 1, "headroom attenuation is reported");
    check(observation.compressorGainReductionDb > 10 && observation.limiterGainReductionDb > 1,
          "compressor and limiter report independent gain reduction");
}

void pullSeekResetsLimiterAndCapture() {
    PullAudioStream stream;
    RackSettings settings;
    settings.limiterEnabled = true;
    constexpr std::uint64_t seekGeneration = 2, songGeneration = 3;
    stream.prepare(Rate, 1024, 0, 1, settings);
    const auto latency = stream.dspLatency();
    check(latency >= Rate * 3 / 1000 && latency <= Rate * 5 / 1000 + 64, "clock sees DSP lookahead");
    stream.setPlaying(true);
    std::vector<float> old(2 * 1024, .8f), next(2 * 8, -.25f);
    check(stream.write(old, 1) == 1024, "queue the outgoing song");
    std::vector<float> output(2 * (3 * latency + 32), 0);
    stream.pull(output);
    check(output.back() > 0, "old song put samples into limiter delay and software queue");

    stream.prepare(Rate, 1024, 3, seekGeneration, settings, 4);
    check(stream.write(old, 1) == 0 && stream.audibleFrames() == 0, "seek starts a new generation");
    stream.setPlaying(true);
    stream.setCapture(true);
    stream.setVolume(.5f);
    check(stream.write(next, seekGeneration) == 8, "post-seek PCM accepted");
    stream.finishInput(seekGeneration);
    stream.pull(output);
    check(stream.drained() && stream.audibleFrames() == latency + 8, "DSP tail is consumed before the stream drains");
    check(std::all_of(output.begin(), output.begin() + 2 * (latency + 1), [](float pcm) { return pcm == 0; }),
          "seek flushes old limiter samples and fades in the new stream");
    check(output[2 * (latency + 1)] == -.03125f && output[2 * (latency + 7)] == -.125f,
          "fade and volume are rendered on the device thread");
    PullAudioStream::CaptureBlock capture;
    check(stream.takeCapture(capture) && capture.firstFrame == 0 && capture.samples[2 * (latency + 7)] == -.125f,
          "captured PCM matches the rendered output");
    stream.prepare(Rate, 1024, 0, songGeneration, settings);
    stream.setPlaying(true);
    stream.pull(output);
    check(!stream.takeCapture(capture) && !stream.inputEnded() && !stream.drained() &&
              std::all_of(output.begin(), output.end(), [](float pcm) { return pcm == 0; }),
          "new song clears capture, drain state and leftover PCM");
}

class TestExtensionNode final : public nekotune::sdk::IDspNode {
  public:
    enum class Operation { Add, Multiply, NonFinite, Throw, Slow };
    explicit TestExtensionNode(Operation operation) : m_operation(operation) {}
    void prepare(nekotune::sdk::DspFormat format) override {
        check(format.sampleRate == Rate && format.channels == 2, "extension receives prepared stereo format");
    }
    void reset() override {}
    void processBlock(nekotune::sdk::DspBlock block, nekotune::sdk::DspParameterSnapshot snapshot) override {
        const float value = snapshot.values.front();
        for (auto &sample : std::span(block.interleaved, block.frames * block.channels))
            sample = m_operation == Operation::Multiply ? sample * value : sample + value;
        if (m_operation == Operation::NonFinite)
            block.interleaved[1] = std::numeric_limits<float>::infinity();
        if (m_operation == Operation::Throw)
            throw std::runtime_error("DSP failure");
        if (m_operation == Operation::Slow)
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }

  private:
    Operation m_operation;
};

void extensionNodesCanBeReorderedAndBypassed() {
    using Op = TestExtensionNode::Operation;
    auto gain = std::make_shared<ExtensionDspLane>(std::make_unique<TestExtensionNode>(Op::Multiply));
    auto offset = std::make_shared<ExtensionDspLane>(std::make_unique<TestExtensionNode>(Op::Add));
    ExtensionDspSlot first, second;
    const std::array<IDspModule *, 2> effects{&first, &second};
    DspChain chain(effects);
    chain.prepare(Rate, ExtensionDspBlockFrames, 2);
    first.bind(offset, {{.1f}, 1, 1}, false);
    second.bind(gain, {{2.f}, 1, 1}, true);
    RackSettings rack;
    rack.enabledEffects = (1u << 1) | (1u << 2);
    check(chain.publish(rack), "ready slots accept hot registration");
    std::array<float, ExtensionDspBlockFrames * 2> pcm;
    const auto renderSettled = [&](float expected) {
        for (int i = 0; i < 8; ++i) {
            pcm.fill(.2f);
            chain.processBlock(pcm, 0, pcm.size() / 2);
        }
        check(std::abs(pcm.back() - expected) < 1e-6f, "custom rack processes in requested order");
    };
    renderSettled(.6f);
    check(chain.configuredRack().clippingRiskMask == (1u << 2), "extension clipping risk is reported");
    std::swap(rack.order[1], rack.order[2]);
    check(chain.publish(rack), "hot reorder extension nodes");
    renderSettled(.5f);
    first.bind(offset, {{.3f}, 1, 2}, false);
    renderSettled(.7f);
    second.bind(nullptr, {}, false);
    rack.enabledEffects &= ~(1u << 2);
    check(chain.publish(rack), "hot-disable one extension node");
    pcm.fill(.2f);
    chain.processBlock(pcm, 0, pcm.size() / 2);
    check(std::all_of(pcm.begin(), pcm.end(), [](float sample) { return std::abs(sample - .5f) < 1e-6f; }),
          "removing an already bypassed slot preserves the remaining rack across the block");
    offset->revoke();
    renderSettled(.2f);
}

void extensionLaneFailsDryBeforeFixedLimiter() {
    using Op = TestExtensionNode::Operation;
    using namespace std::chrono_literals;
    for (const auto [operation, expected] : {std::pair{Op::NonFinite, ExtensionDspFault::NonFinite},
                                            std::pair{Op::Throw, ExtensionDspFault::Exception},
                                            std::pair{Op::Slow, ExtensionDspFault::Timeout}}) {
        ExtensionDspLane lane(std::make_unique<TestExtensionNode>(operation));
        const std::array<float, 4> dry{.25f, -.25f, .5f, -.5f};
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 5 && lane.available(); ++i) {
            auto pcm = dry;
            lane.process(pcm, {Rate, 2, ExtensionDspBlockFrames}, 1, {{.5f}, 1, 1});
            check(pcm == dry, "a partial or late extension write cannot replace dry PCM");
        }
        check(std::chrono::steady_clock::now() - start < 125ms, "extension timeout cannot stall PCM production");
        check(lane.fault() == expected && !lane.available(), "extension fault causes sticky bypass");
    }
    PullAudioStream stream;
    RackSettings rear;
    rear.limiterEnabled = true;
    check(stream.prepare(Rate, 512, 0, 1, rear, 0, true), "prepare fixed limiter for producer sideband");
    stream.setPlaying(true);
    stream.setTelemetryEnabled(true);
    std::array<float, 512> dry;
    dry.fill(1.5f);
    DspObservation source;
    source.rack.route = 2;
    source.rack.clippingRiskMask = 1u << 1;
    source.compressorGainReductionDb = 4;
    check(stream.write(dry, 1, &source, stream.telemetrySubscription()) == 256, "queue producer DSP observations alongside PCM");
    std::array<float, 128> pcm;
    stream.pull(pcm);
    auto telemetry = stream.takeTelemetry();
    check(telemetry && telemetry->dsp.rack.route == 2 && telemetry->dsp.rack.limiterActive &&
              telemetry->dsp.compressorGainReductionDb == 4, "partial reads preserve producer rack and fixed limiter");
    stream.pull(pcm);
    telemetry = stream.takeTelemetry();
    check(telemetry && telemetry->dsp.limiterGainReductionDb > 0 && telemetry->peak <= 1,
          "fixed limiter protects output with a producer rack");
    stream.setTelemetryEnabled(false);
    stream.pull(pcm);
    check(!stream.takeTelemetry(), "unsubscribed producer observations stop broadcasting");
}

void directPathRequiresRateLayoutAndNoMix() {
    check(canBypassResampler(48000, 48000, true, false), "matched stereo PCM can bypass SRC");
    check(!canBypassResampler(44100, 48000, true, false) && !canBypassResampler(48000, 48000, false, false) &&
              !canBypassResampler(48000, 48000, true, true) && !canBypassResampler(48000, 48000, true, false, 1.1) &&
              !canBypassResampler(0, 0, true, false),
          "conversion, mixing, rate changes and unknown formats prevent a direct path");
}

void loudnessUsesWeightedGatedWindows() {
    EbuR128 meter;
    const auto reference = stereoTone(3 * Rate, 1000, std::pow(10., -23. / 20));
    // Deliberately split inside 100 ms measurement hops.
    for (std::size_t start = 0; start < reference.size(); start += 2 * Block)
        check(meter.push(std::span(reference).subspan(start, std::min(2 * Block, reference.size() - start))),
              "accept a complete stereo chunk");
    const auto loudness = meter.integratedLufs();
    check(loudness && std::abs(*loudness + 23) < .05, "1 kHz stereo alignment tone measures -23 LUFS");
    const auto quiet = stereoTone(6 * Rate, 1000, std::pow(10., -50. / 20));
    check(meter.push(quiet), "add quiet programme material");
    const auto gated = meter.integratedLufs();
    check(gated && std::abs(*gated + 23) < .25, "relative gate excludes quiet programme blocks");
    const auto partial = stereoTone(Rate / 10 - 1, 1000, 1);
    check(meter.push(partial), "add an incomplete gating window");
    meter.finish();
    check(meter.integratedLufs() == gated, "an incomplete final gating window is excluded");

    EbuR128 shortClip, silence, bass;
    check(shortClip.push(std::span(reference).first((Rate * 4 / 10 - 1) * 2)), "add a short clip");
    shortClip.finish();
    check(!shortClip.integratedLufs(), "a clip shorter than 400 ms has no integrated result");
    check(silence.push(stereoTone(Rate, 1000, .00001)), "add a signal below the absolute gate");
    check(!silence.integratedLufs(), "the -70 LUFS absolute gate suppresses noise");
    check(bass.push(stereoTone(Rate, 40, std::pow(10., -23. / 20))), "measure low-frequency weighting");
    check(bass.integratedLufs() && *bass.integratedLufs() < -27, "K-weighting attenuates low frequencies");

    EbuR128 peakMeter;
    check(peakMeter.push(stereoTone(Rate / 10, Rate / 4, 1, std::numbers::pi / 4)), "measure inter-sample peak");
    peakMeter.finish();
    check(std::abs(peakMeter.truePeak() - 1) < .04, "true peak detects the reconstructed fs/4 sine");
}

} // namespace

int main() {
    try {
        disabledRackPreservesEveryBit();
        equalizerKeepsPreampAndAutomaticHeadroom();
        parametricFilterDirections();
        smoothParametricSweepsAndSteadyCoefficientBudget();
        lowFrequencyAtHighSampleRates();
        apoTextRoundTripsAndDiagnoses();
        legacySettingsPromoteWithoutChangingResponse();
        concurrentReorderKeepsRackCoherent();
        bypassDrainsThenStopsProcessing();
        fixedLookaheadAndLimiterBypass();
        limiterProtectsInterSamplePeaks();
        loudnessUsesWeightedGatedWindows();
        compressorCurveEnvelopeAndLinking();
        stereoFieldPreservesOrthogonalComponents();
        crossfeedLowPassSideAndChannelBlend();
        channelMatrixRoutesAndCombines();
        builtinsSmoothChangesReorderAndProtectOutput();
        ringWraparoundAndGenerationIsolation();
        ringConcurrentBlockTransfer();
        ringConcurrentGenerationChanges();
        pullPlaybackClockAndDrain();
        convolutionImpulseLatencyAndWaveFormats();
        convolutionMatchesReferenceForAllLayouts();
        convolutionRejectsInvalidImpulseFiles();
        convolutionPublishesFromBackgroundWithoutRenderThreadReclamation();
        convolutionTailDrainsThroughPullStream();
        pullSignalTelemetryObservesOutputAndClearsOnUnsubscribe();
        protectionAndCompressorTelemetry();
        pullSeekResetsLimiterAndCapture();
        directPathRequiresRateLayoutAndNoMix();
        extensionNodesCanBeReorderedAndBypassed();
        extensionLaneFailsDryBeforeFixedLimiter();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
