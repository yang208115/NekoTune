#include "audio_engine/apo_preset.h"
#include "audio_engine/audio_output_device.h"
#include "audio_engine/dsp_chain.h"
#include "audio_engine/ebu_r128.h"
#include "audio_engine/pull_audio_stream.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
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
        ringWraparoundAndGenerationIsolation();
        ringConcurrentBlockTransfer();
        ringConcurrentGenerationChanges();
        pullPlaybackClockAndDrain();
        pullSeekResetsLimiterAndCapture();
        directPathRequiresRateLayoutAndNoMix();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
