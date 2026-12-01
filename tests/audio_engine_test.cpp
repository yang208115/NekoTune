#include "audio_engine/apo_preset.h"
#include "audio_engine/dsp_chain.h"
#include "audio_engine/ebu_r128.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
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
    settings.enabledEffects = EqualizerEffect; // Flat is an enabled effect.
    settings.meterEnabled = true;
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
    settings.gainsDb[5] = 9;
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
}

void legacySettingsPromoteWithoutChangingResponse() {
    for (const int rate : {44100, 48000, 192000}) {
        DspChain basic, pro;
        basic.prepare(rate, Block, 2);
        pro.prepare(rate, Block, 2);
        RackSettings settings;
        settings.enabledEffects = EqualizerEffect;
        settings.preampDb = -1.5;
        settings.gainsDb = {2, 3, -1, 4, -5, 0, -2, 4, 1, 5};
        check(basic.publish(settings), "publish old ten-band settings");
        const auto migrated = legacyEqBands(settings.gainsDb, rate);
        settings.parametricBands = migrated;
        check(pro.publish(settings), "publish the migrated ten-band settings");
        auto a = stereoTone(5000, 147, .1);
        auto b = a;
        render(basic, a, 2);
        render(pro, b, 2);
        check(a == b, "legacy one-octave EQ and migrated settings produce identical samples");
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
    second.order = {0, 2, 1};
    second.preampDb = 0;
    auto invalid = first;
    invalid.order = {0, 2, 2};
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
    render(chain, pcm, 2);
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
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
