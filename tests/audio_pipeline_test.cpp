#include "infrastructure/playback/ffmpeg_playback_backend.h"
#include "infrastructure/playback/impulse_file.h"
#include "infrastructure/playback/pcm_decoder.h"
#include "infrastructure/playback/pcm_renderer.h"
#include "infrastructure/playback/pcm_dsp.h"
#include "infrastructure/playback/pcm_output_clock.h"
#include "application/playback/audio_settings_service.h"
#include "domain/playback/transition_policy.h"
#include "ipc/serialization/audio_serialization.h"
#include "ipc/audio_telemetry_publisher.h"
#include "support/audio_backend.h"
#include "support/store_fixture.h"
#include <QFile>
#include <QJsonArray>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>
#include <bit>
#include <cmath>
#include <numbers>
#include <limits>
#include <mutex>
using namespace nekotune;
namespace {
std::vector<float> wave(int frames, int rate, double frequency = 997, double amplitude = .25, int offset = 0) {
    std::vector<float> result(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const float sample = float(amplitude * std::sin(2 * std::numbers::pi * frequency * (i + offset) / rate));
        result[size_t(i) * 2] = sample;
        result[size_t(i) * 2 + 1] = sample;
    }
    return result;
}
bool wav(const QString &path, int rate, const std::vector<float> &samples, int channels = 2) {
    QByteArray bytes;
    auto u16 = [&](quint16 value) {
        auto v = qToLittleEndian(value);
        bytes.append(reinterpret_cast<const char *>(&v), 2);
    };
    auto u32 = [&](quint32 value) {
        auto v = qToLittleEndian(value);
        bytes.append(reinterpret_cast<const char *>(&v), 4);
    };
    const auto size = quint32(samples.size() * sizeof(float));
    bytes.append("RIFF", 4);
    u32(size + 36);
    bytes.append("WAVEfmt ", 8);
    u32(16);
    u16(3);
    u16(quint16(channels));
    u32(quint32(rate));
    u32(quint32(rate * channels * 4));
    u16(quint16(channels * 4));
    u16(32);
    bytes.append("data", 4);
    u32(size);
    for (float sample : samples)
        u32(std::bit_cast<quint32>(sample));
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
std::vector<float> render(PcmRenderer &renderer, std::vector<PcmBoundary> *boundaries = nullptr) {
    std::vector<float> output;
    renderer.releasePlanWait();
    renderer.finishAfterCurrent();
    QElapsedTimer timer;
    timer.start();
    while (!renderer.finished() && timer.elapsed() < 5000) {
        auto chunk = renderer.render(257);
        output.insert(output.end(), chunk.begin(), chunk.end());
        auto events = renderer.takeBoundaries();
        for (const auto &event : events)
            if (event.token)
                renderer.finishAfterCurrent();
        if (boundaries)
            boundaries->insert(boundaries->end(), events.begin(), events.end());
        if (chunk.empty())
            QTest::qSleep(1);
    }
    return output;
}
double rms(std::span<const float> samples) {
    double energy = 0;
    for (float sample : samples)
        energy += double(sample) * sample;
    return std::sqrt(energy / std::max<size_t>(1, samples.size()));
}
class PipelineDspNode final : public sdk::IDspNode {
  public:
    explicit PipelineDspNode(bool invalid = false) : m_invalid(invalid) {}
    void prepare(sdk::DspFormat) override {}
    void reset() override {}
    void processBlock(sdk::DspBlock block, sdk::DspParameterSnapshot snapshot) override {
        const std::span pcm(block.interleaved, std::size_t(block.frames) * block.channels);
        for (auto &sample : pcm)
            sample *= snapshot.values.front();
        if (m_invalid)
            pcm.back() = std::numeric_limits<float>::quiet_NaN();
    }

  private:
    bool m_invalid;
};

class CallbackTestOutput final : public audio::IAudioOutputDevice {
  public:
    explicit CallbackTestOutput(int negotiatedRate = 0) : m_negotiatedRate(negotiatedRate) {}
    audio::OutputDeviceFormat open(const audio::OutputDeviceConfig &config, audio::OutputCallbacks callbacks) override {
        std::lock_guard lock(m_mutex);
        m_callbacks = callbacks;
        const int rate = m_negotiatedRate ? m_negotiatedRate : config.sampleRate;
        return {rate, rate, 480, true, config.name, "virtual", config.exclusive};
    }
    bool start() override {
        std::lock_guard lock(m_mutex);
        m_started = true;
        ++m_generation;
        return true;
    }
    void close() noexcept override {
        std::lock_guard lock(m_mutex);
        m_started = false;
        m_callbacks = {};
    }
    int generation() {
        std::lock_guard lock(m_mutex);
        return m_generation;
    }
    bool pull(std::span<float> samples) {
        std::lock_guard lock(m_mutex);
        if (m_started)
            m_callbacks.pull(m_callbacks.context, samples);
        return m_started;
    }
    void unplug() {
        std::lock_guard lock(m_mutex);
        if (m_callbacks.deviceLost)
            m_callbacks.deviceLost(m_callbacks.context);
    }

  private:
    std::mutex m_mutex;
    audio::OutputCallbacks m_callbacks;
    bool m_started = false;
    int m_generation = 0;
    int m_negotiatedRate = 0;
};
class DeferredResolver : public ISourceResolver {
  public:
    std::vector<Completion> pending;
    QList<QUrl> released;
    void resolve(const SongMetadata &, Completion done) override { pending.push_back(std::move(done)); }
    void release(const QUrl &url) override { released.push_back(url); }
    void complete(size_t index, const QUrl &url) {
        auto callback = std::move(pending.at(index));
        callback(url);
    }
};
class TransitionAudio : public TestAudioBackend {
  public:
    QUrl url;
    PreloadRequest request;
    int loads = 0, stops = 0, plays = 0;
    QString name = "ffmpeg";
    qint64 clock = 0;
    bool preloading = false;
    EqualizerSettings currentEq;
    audio::EffectsRackSettings currentRack;
    ExtensionDspProgram extensionProgram;
    TransitionAudio() { rateSupported = false; }
    QString backendName() const override { return name; }
    BackendCapabilities backendCapabilities() const override { return {true, true, true, false, true}; }
    void setEqualizer(const EqualizerSettings &settings) override { currentEq = settings; }
    void setEffectsRack(const audio::EffectsRackSettings &settings) override { currentRack = settings; }
    void setExtensionDspProgram(const ExtensionDspProgram &program) override { extensionProgram = program; }
    int outputSampleRate() const override { return 48000; }
    void setSource(const QUrl &value) override {
        url = value;
        ++loads;
        clock = 0;
        if (!value.isEmpty())
            emit metadataChanged();
    }
    QUrl source() const override { return url; }
    void play() override {
        ++plays;
        emit stateChanged(PlayerState::Playing);
    }
    void pause() override { emit stateChanged(PlayerState::Paused); }
    void stop() override {
        ++stops;
        emit stateChanged(PlayerState::Stopped);
    }
    void seek(qint64 value) override {
        clock = value;
        emit seeked(value);
    }
    bool seekable() const override { return true; }
    void setVolume(double) override {}
    double volume() const override { return .8; }
    qint64 position() const override { return clock; }
    qint64 duration() const override { return 1000; }
    AudioMetadata metadata() const override { return {url.fileName(), "artist", "album"}; }
    void preloadNext(const PreloadRequest &value) override {
        request = value;
        preloading = true;
    }
    void cancelPreload() override { preloading = false; }
    void start() {
        url = request.source;
        preloading = false;
        emit nextTrackStarted(request.token);
    }
};
} // namespace
class AudioPipelineTest : public QObject {
    Q_OBJECT
  private slots:
    void nativeSignalPathMatchesPlayback() {
        constexpr int rate = 48000;
        QTemporaryDir dir;
        const auto aligned = dir.filePath("aligned.wav"), mismatched = dir.filePath("mismatched.wav");
        QVERIFY(wav(aligned, rate, std::vector<float>(rate * 2, .25f)));
        QVERIFY(wav(mismatched, 44100, std::vector<float>(44100 * 2, .25f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, "Virtual DAC", rate, true, true});
        const auto flat = parseAudioSettings({{"equalizer", QJsonObject{{"enabled", true}, {"preset", "flat"}}}});
        QVERIFY(flat);
        backend.setEqualizer(flat.value().equalizer);
        QTRY_VERIFY(backend.signalPath().dspActive()); // Visible even before a stream opens.
        backend.setEqualizer({});
        backend.setVolume(1);
        backend.setSource(QUrl::fromLocalFile(aligned));
        backend.play();
        QTRY_VERIFY(backend.signalPath().resamplerBypassed);
        const auto direct = backend.signalPath();
        QVERIFY(!direct.dspActive() && direct.rack.limiterActive);
        QCOMPARE(direct.limiterLookaheadFrames, 192);
        QCOMPARE(direct.device, "Virtual DAC");
        QCOMPARE(direct.outputMode, "exclusive");
        QCOMPARE(direct.outputSampleRate, rate);
        QCOMPARE(direct.routes.size(), 1);
        QCOMPARE(direct.routes.front().decoded.codec, "pcm_f32le");
        QCOMPARE(direct.routes.front().decoded.channels, 2);
        QCOMPARE(direct.routes.front().decoded.bitDepth, 32);
        QCOMPARE(direct.bitPerfectReasons(), QStringList{"limiter_enabled"});
        auto candidate = direct;
        candidate.rack.limiterActive = false;
        QVERIFY(audioSignalPathJson(candidate).value("bit_perfect_candidate").toBool());

        backend.setSignalTelemetryEnabled(true);
        std::array<float, 512 * 2> block{};
        QVERIFY(output->pull(block));
        const auto sample = backend.takeSignalTelemetry();
        QVERIFY(sample && sample->peak == .25f && !sample->dsp.rack.route);
        QCOMPARE(backend.signalPath(), direct);

        backend.setEqualizer(flat.value().equalizer);
        QTRY_VERIFY(backend.signalPath().dspActive());
        auto path = audioSignalPathJson(backend.signalPath());
        QVERIFY(path.value("dspActive").toBool() && path.value("resampler_bypassed").toBool());
        QCOMPARE(path.value("rack").toObject().value("order").toArray(), QJsonArray{"equalizer"});
        QVERIFY(path.value("bit_perfect_reasons").toArray().contains("dsp_active"));
        backend.setSignalTelemetryEnabled(false);

        backend.setSource(QUrl::fromLocalFile(mismatched));
        backend.play();
        QTRY_VERIFY(backend.signalPath().outputSampleRate == rate && !backend.signalPath().resamplerBypassed);
        path = audioSignalPathJson(backend.signalPath());
        QVERIFY(!path.value("bit_perfect_candidate").toBool());
        QVERIFY(path.value("bit_perfect_reasons").toArray().contains("sample_rate_mismatch"));
        QCOMPARE(backend.signalPath().routes.front().decoded.sampleRate, 44100);
    }

    void nativePlaybackBypassesFaultyExtensionAndKeepsLimiter() {
        constexpr int rate = 48000;
        using audio::ExtensionDspLane;
        QTemporaryDir dir;
        const auto source = dir.filePath("dsp.wav");
        QVERIFY(wav(source, rate, std::vector<float>(4 * rate * 2, .3f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, "DSP test", rate, true, true});
        ExtensionDspProgram program;
        const auto good = std::make_shared<ExtensionDspLane>(std::make_unique<PipelineDspNode>());
        const auto bad = std::make_shared<ExtensionDspLane>(std::make_unique<PipelineDspNode>(true));
        program.bindings[0] = {"test.dsp/gain", "Gain", good, {{4}, 1, 1}, true, true};
        program.bindings[1] = {"test.dsp/bad", "Bad", bad, {{.1f}, 1, 1}, true, true};
        backend.setExtensionDspProgram(program);
        backend.setSignalTelemetryEnabled(true);
        backend.setVolume(1);
        backend.setSource(QUrl::fromLocalFile(source));
        backend.play();
        QTRY_VERIFY(output->generation() > 0);
        QCOMPARE(bad->fault(), audio::ExtensionDspFault::NonFinite);
        // The registry's fault update republishes the route without the failed slot.
        backend.setExtensionDspProgram(program);
        QTRY_COMPARE(backend.signalPath().extensionDsp.value(2).error, QString("extension_dsp_non_finite"));
        const auto path = audioSignalPathJson(backend.signalPath());
        const auto rack = path.value("rack").toObject();
        QCOMPARE(rack.value("order").toArray(), QJsonArray{"test.dsp/gain"});
        const auto modules = rack.value("modules").toObject();
        QVERIFY(modules.value("test.dsp/gain").toObject().value("clippingRisk").toBool());
        QVERIFY(!modules.value("test.dsp/bad").toObject().value("active").toBool());
        std::array<float, 512 * 2> block;
        QVERIFY(output->pull(block));
        auto sample = backend.takeSignalTelemetry();
        QVERIFY(sample && sample->peak > .8f && sample->peak <= 1 && sample->dsp.limiterGainReductionDb > 0);
        QVERIFY(std::all_of(block.begin(), block.end(), [](float v) { return std::isfinite(v); }));
        program.bindings[0].enabled = false;
        backend.setExtensionDspProgram(program);
        QTRY_VERIFY(!backend.signalPath().dspActive());
        backend.setSignalTelemetryEnabled(false);
        QVERIFY(!backend.takeSignalTelemetry());
    }

    void nativeSignalPathReportsBothReplayGainRoutesDuringCrossfade() {
        constexpr int rate = 48000;
        QTemporaryDir dir;
        const auto first = QUrl::fromLocalFile(dir.filePath("outgoing.wav"));
        const auto second = QUrl::fromLocalFile(dir.filePath("incoming.wav"));
        QVERIFY(wav(first.toLocalFile(), rate, std::vector<float>(rate * 2, .2f)));
        QVERIFY(wav(second.toLocalFile(), rate, std::vector<float>(rate * 2, .2f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, {}, rate, true});
        QSignalSpy ready(&backend, &IPlaybackBackend::nextReady);
        backend.setReplayGain({"track", 1});
        backend.setSource(first);
        backend.preloadNext({second, 87, TransitionStrategy::Crossfade, .25});
        QTRY_COMPARE(ready.count(), 1);
        ReplayGainData outgoing;
        outgoing.trackGainDb = -7;
        outgoing.trackSource = "analysis";
        ReplayGainData incoming;
        incoming.trackGainDb = 5;
        incoming.trackPeak = 1;
        incoming.trackSource = "analysis";
        backend.updateReplayGainData(first, outgoing);
        backend.updateReplayGainData(second, incoming);
        backend.authorizeTransition(87);
        backend.finishAfterCurrent();
        backend.play();
        QTRY_COMPARE(output->generation(), 1);

        std::array<float, 480 * 2> block{};
        for (int i = 0; i < 150 && !backend.signalPath().mixing; ++i) {
            QVERIFY(output->pull(block));
            QTest::qWait(3);
        }
        const auto mixed = backend.signalPath();
        QVERIFY(mixed.mixing && !mixed.resamplerBypassed);
        QCOMPARE(mixed.replayGainMode, "track");
        QCOMPARE(mixed.routes.size(), 2);
        QCOMPARE(mixed.routes[0].role, "outgoing");
        QCOMPARE(mixed.routes[0].replayGain.gainDb, -6);
        QCOMPARE(mixed.routes[1].role, "incoming");
        QCOMPARE(mixed.routes[1].replayGain.gainDb, 0);
        QVERIFY(mixed.routes[1].replayGain.peakLimited);
        QVERIFY(mixed.bitPerfectReasons().contains("crossfade"));
        for (int i = 0; i < 50 && backend.signalPath().mixing; ++i) {
            QVERIFY(output->pull(block));
            QTest::qWait(3);
        }
        QTRY_VERIFY(backend.signalPath().resamplerBypassed);
        QCOMPARE(backend.signalPath().routes.size(), 1);
        QCOMPARE(backend.signalPath().routes[0].role, "current");
    }

    void audioTelemetryIsRateLimitedAndScopedToSubscriber() {
        constexpr int rate = 48000;
        QTemporaryDir dir;
        const auto path = dir.filePath("loud.wav");
        QVERIFY(wav(path, rate, std::vector<float>(rate * 4, 2.f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, {}, rate, true});
        IpcRouter router;
        AudioTelemetryPublisher publisher(router, backend);
        QObject hiddenPanel;
        auto secondClient = std::make_unique<QObject>();
        QList<QJsonObject> firstEvents, secondEvents;
        const IpcRouter::Peer first{&hiddenPanel, [&](auto event) { firstEvents.append(std::move(event)); }};
        const IpcRouter::Peer second{secondClient.get(), [&](auto event) { secondEvents.append(std::move(event)); }};
        const auto subscribe = [&](const IpcRouter::Peer &peer, QJsonValue enabled) {
            QJsonObject reply;
            router.dispatch({{"id", 71}, {"method", "player.subscribe_audio_telemetry"},
                             {"params", QJsonObject{{"enabled", enabled}}}},
                            [&](auto response) { reply = response; }, peer);
            return reply;
        };
        QCOMPARE(subscribe(first, "true").value("status").toString(), "error");
        QCOMPARE(subscribe({}, true).value("status").toString(), "error");

        audio::EffectsRackSettings rack;
        rack.effects.compressor = {true, -24, 2, .1, 100, 0, 6, .25};
        backend.setEffectsRack(rack);
        backend.setVolume(1);
        backend.setSource(QUrl::fromLocalFile(path));
        backend.play();
        QTRY_COMPARE(output->generation(), 1);
        std::array<float, 480 * 2> block{};
        QTimer simulateDevice;
        connect(&simulateDevice, &QTimer::timeout, this, [&] { output->pull(block); });
        simulateDevice.start(10);
        QTest::qWait(50);
        QVERIFY(!backend.takeSignalTelemetry());
        QVERIFY(firstEvents.isEmpty() && secondEvents.isEmpty());

        const auto response = subscribe(first, true);
        QCOMPARE(response.value("id").toInt(), 71);
        QCOMPARE(response.value("status").toString(), "ok");
        QCOMPARE(subscribe(first, true).value("status").toString(), "ok");
        QTRY_VERIFY(firstEvents.size() >= 2);
        QVERIFY(secondEvents.isEmpty());
        const auto event = firstEvents.back();
        QCOMPARE(event.value("event").toString(), "player.audio_telemetry");
        const auto meters = event.value("audio_telemetry").toObject();
        const auto observedRack = meters.value("rack").toObject();
        const auto compressor = observedRack.value("modules").toObject().value("compressor").toObject();
        const auto limiter = observedRack.value("limiter").toObject();
        QVERIFY(compressor.value("active").toBool() && compressor.value("clippingRisk").toBool());
        QVERIFY(compressor.value("gainReductionDb").toDouble() > 10);
        QVERIFY(limiter.value("engaged").toBool() && limiter.value("gainReductionDb").toDouble() > 1);
        QVERIFY(meters.value("pre_limiter_overload").toBool() && !meters.value("clipped").toBool());
        QVERIFY(meters.value("peak").toDouble() < 1 && meters.value("rms").toDouble() > 0);

        QCOMPARE(subscribe(second, true).value("status").toString(), "ok");
        const auto earlier = secondEvents.size();
        QTest::qWait(170);
        const auto updates = secondEvents.size() - earlier;
        QVERIFY(updates >= 1 && updates <= 5);
        QCOMPARE(subscribe(first, false).value("status").toString(), "ok");
        const auto firstCount = firstEvents.size(), secondCount = secondEvents.size();
        QTRY_VERIFY(secondEvents.size() > secondCount);
        QCOMPARE(firstEvents.size(), firstCount);
        QCOMPARE(subscribe(second, false).value("status").toString(), "ok");
        const auto unsubscribedCount = secondEvents.size();
        QTest::qWait(90);
        QCOMPARE(secondEvents.size(), unsubscribedCount);
        QVERIFY(!backend.takeSignalTelemetry());

        QCOMPARE(subscribe(second, true).value("status").toString(), "ok");
        QTRY_VERIFY(secondEvents.size() > unsubscribedCount);
        secondClient.reset(); // A dropped connection must also stop collection.
        const auto lastCount = secondEvents.size();
        QTest::qWait(90);
        QCOMPARE(secondEvents.size(), lastCount);
        QCOMPARE(firstEvents.size(), firstCount);
        QVERIFY(!backend.takeSignalTelemetry());
    }

    void nativeAdapterPullSeekSwitchAndDrain() {
        constexpr int rate = 48000;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto first = directory.filePath("seek.wav"), second = directory.filePath("next.wav");
        std::vector<float> pcm(rate * 2, .25f);
        std::fill(pcm.begin() + rate, pcm.end(), -.5f);
        QVERIFY(wav(first, rate, pcm));
        QVERIFY(wav(second, rate, std::vector<float>(3456 * 2, .375f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, {}, rate, true});
        QSignalSpy ended(&backend, &IPlaybackBackend::ended);
        QSignalSpy seeked(&backend, &IPlaybackBackend::seeked);
        QSignalSpy failed(&backend, &IPlaybackBackend::audioOutputError);
        backend.setVolume(1);
        backend.setPcmCaptureEnabled(true);
        backend.setSource(QUrl::fromLocalFile(first));
        backend.play();
        QTRY_COMPARE_WITH_TIMEOUT(output->generation(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.seekable() && backend.resamplerBypassed(), 3000);
        QCOMPARE(backend.outputSampleRate(), rate);

        std::array<float, 512 * 2> block{};
        QVERIFY(output->pull(block));
        QCOMPARE(block.back(), .25f);
        QTest::qWait(5);
        QCOMPARE(backend.position(), 0); // Neither DSP nor the device queue has caught up yet.
        for (int i = 0; i < 4; ++i) {
            QVERIFY(output->pull(block));
            QTest::qWait(2);
        }
        QTRY_VERIFY_WITH_TIMEOUT(backend.position() >= 20, 3000);
        const auto captured = backend.takePcmBlocks();
        QVERIFY(!captured.isEmpty());
        QVERIFY(std::any_of(captured.cbegin(), captured.cend(), [](const auto &part) {
            return std::find(part.samples.cbegin(), part.samples.cend(), .25f) != part.samples.cend();
        }));
        QCOMPARE(ended.count(), 0);

        QSignalSpy metadata(&backend, &IPlaybackBackend::metadataChanged);
        for (int i = 0; i < 10; ++i)
            backend.seek(510 + i * 10);
        // The owner's public generation rejects intermediate metadata.
        // Check the exact last seek and the new stream's first callback.
        QTRY_COMPARE_WITH_TIMEOUT(metadata.count(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(output->generation() > 1, 5000);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(output->pull(block));
            QVERIFY(std::all_of(block.begin(), block.end(), [](float sample) { return sample <= 0; }));
            QTest::qWait(2);
        }
        QCOMPARE(block.back(), -.5f);
        QTRY_COMPARE_WITH_TIMEOUT(seeked.count(), 1, 3000);
        QVERIFY(seeked.front().front().toLongLong() >= 600);
        const auto afterSeekCapture = backend.takePcmBlocks();
        QVERIFY(!afterSeekCapture.isEmpty());
        for (const auto &part : afterSeekCapture) {
            QVERIFY(part.generation != captured.front().generation);
            QVERIFY(std::all_of(part.samples.cbegin(), part.samples.cend(), [](float sample) { return sample <= 0; }));
        }

        const auto afterSeek = output->generation();
        backend.setSource(QUrl::fromLocalFile(second));
        backend.play();
        backend.finishAfterCurrent();
        QTRY_COMPARE_WITH_TIMEOUT(output->generation(), afterSeek + 1, 3000);
        // Consume enough to hear the new song, but stop before the device
        // queue has played the final submitted PCM and DSP tail.
        for (int i = 0; i < 7; ++i) {
            QVERIFY(output->pull(block));
            QVERIFY(std::all_of(block.begin(), block.end(), [](float sample) { return sample >= 0; }));
            QTest::qWait(2);
        }
        QCOMPARE(ended.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(backend.position() >= 40, 3000);
        for (int i = 0; i < 4 && ended.isEmpty(); ++i) {
            output->pull(block);
            QTest::qWait(4);
        }
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 3000);
        QCOMPARE(backend.position(), 72);
        QCOMPARE(failed.count(), 0);

        backend.setSource(QUrl::fromLocalFile(first));
        backend.play();
        QTRY_COMPARE_WITH_TIMEOUT(output->generation(), afterSeek + 2, 3000);
        output->unplug();
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 3000);
        QVERIFY(!backend.audioOutputAvailable());
        QVERIFY(!output->pull(block));
    }

    void nativeAdapterDefersGaplessBoundaryUntilAudible() {
        constexpr int rate = 48000;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto first = directory.filePath("first.wav"), second = directory.filePath("second.wav");
        QVERIFY(wav(first, rate, std::vector<float>(4800 * 2, .2f)));
        QVERIFY(wav(second, rate, std::vector<float>(2400 * 2, -.2f)));

        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, {}, rate, true});
        QSignalSpy ready(&backend, &IPlaybackBackend::nextReady);
        QSignalSpy transition(&backend, &IPlaybackBackend::nextTrackStarted);
        QSignalSpy ended(&backend, &IPlaybackBackend::ended);
        backend.setVolume(1);
        const auto initial = QUrl::fromLocalFile(first);
        const auto following = QUrl::fromLocalFile(second);
        backend.setSource(initial);
        backend.preloadNext({following, 41, TransitionStrategy::Gapless});
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 3000);
        backend.authorizeTransition(41);
        backend.finishAfterCurrent();
        backend.play();
        QTRY_COMPARE_WITH_TIMEOUT(output->generation(), 1, 3000);

        std::array<float, 512 * 2> block{};
        for (int i = 0; i < 10; ++i) {
            QVERIFY(output->pull(block));
            QTest::qWait(2);
        }
        QCOMPARE(transition.count(), 0);
        QCOMPARE(backend.source(), initial);
        QVERIFY(output->pull(block));
        QTRY_COMPARE_WITH_TIMEOUT(transition.count(), 1, 3000);
        QCOMPARE(transition.front().front().toULongLong(), quint64(41));
        QCOMPARE(backend.source(), following);
        QCOMPARE(ended.count(), 0);
        for (int i = 0; i < 8 && ended.isEmpty(); ++i) {
            output->pull(block);
            QTest::qWait(3);
        }
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 3000);
        QCOMPARE(backend.position(), 50);
        QCOMPARE(output->generation(), 1);
    }

    void decoderRingPreservesSamples_data() {
        QTest::addColumn<quint64>("capacityBytes");
        QTest::addColumn<quint64>("expectedBytes");
        QTest::newRow("small-ring") << quint64(32 * 1024) << quint64(32 * 1024);
        QTest::newRow("default-local") << quint64(0) << quint64(3 * 1024 * 1024);
    }
    void decoderRingPreservesSamples() {
        QFETCH(quint64, capacityBytes);
        QFETCH(quint64, expectedBytes);
        QTemporaryDir directory;
        const size_t capacityFrames = size_t(expectedBytes) / (2 * sizeof(float));
        const auto samples = wave(int(capacityFrames * 3 + 17), 48000);
        const auto path = directory.filePath("ring.wav");
        QVERIFY(wav(path, 48000, samples));
        PcmDecoder decoder(QUrl::fromLocalFile(path), 0, size_t(capacityBytes));
        QTRY_COMPARE_WITH_TIMEOUT(decoder.available(), capacityFrames, 3000);
        QVERIFY(!decoder.info().eof);
        std::vector<float> chunk(4093 * 2);
        size_t offset = 0;
        QElapsedTimer timer;
        timer.start();
        while (offset < samples.size() && timer.elapsed() < 5000) {
            QVERIFY(decoder.available() <= capacityFrames);
            const auto count = decoder.read(chunk.data(), chunk.size() / 2) * 2;
            if (!count) {
                QTest::qSleep(1);
                continue;
            }
            QVERIFY(offset + count <= samples.size());
            QVERIFY(std::equal(chunk.begin(), chunk.begin() + std::ptrdiff_t(count),
                               samples.begin() + std::ptrdiff_t(offset)));
            offset += count;
        }
        QCOMPARE(offset, samples.size());
        QTRY_VERIFY_WITH_TIMEOUT(decoder.info().eof, 3000);
        QVERIFY2(decoder.info().error.isEmpty(), qPrintable(decoder.info().error));
        QCOMPARE(decoder.info().decodedFrames, qint64(samples.size() / 2));
        QCOMPARE(decoder.available(), size_t(0));
    }
    void decoderBackpressureCancellation() {
        QTemporaryDir directory;
        const auto path = directory.filePath("cancel.wav");
        QVERIFY(wav(path, 48000, wave(48000, 48000)));
        for (int i = 0; i < 50; ++i) {
            auto decoder = std::make_unique<PcmDecoder>(QUrl::fromLocalFile(path), 0, 32 * 1024);
            QTRY_COMPARE_WITH_TIMEOUT(decoder->available(), size_t(4096), 3000);
            QVERIFY(!decoder->info().eof);
            // Alternate full-buffer cancellation and cancellation just after a wakeup.
            float sample[2];
            if (i % 2)
                QCOMPARE(decoder->read(sample, 1), size_t(1));
            QElapsedTimer timer;
            timer.start();
            decoder->cancel();
            decoder->cancel();
            decoder.reset();
            QVERIFY(timer.elapsed() < 1000);
        }
    }
    void compressedPadding_data() {
        QTest::addColumn<QString>("name");
        for (const auto &name : {"trim.flac", "trim.mp3", "trim.m4a", "trim.opus"})
            QTest::newRow(name) << QString::fromUtf8(name);
    }
    void compressedPadding() {
        QFETCH(QString, name);
        const auto url =
            QUrl::fromLocalFile(QStringLiteral(NEKOTUNE_SOURCE_DIR) + "/tests/fixtures/audio-pipeline/" + name);
        auto decoder = std::make_shared<PcmDecoder>(url);
        QTRY_VERIFY_WITH_TIMEOUT(decoder->info().eof, 3000);
        QVERIFY2(decoder->info().error.isEmpty(), qPrintable(decoder->info().error));
        QCOMPARE(decoder->info().sampleRate, 48000);
        QCOMPARE(decoder->available(), size_t(16800));
        PcmRenderer renderer(48000, decoder);
        const auto samples = render(renderer);
        QCOMPARE(samples.size(), size_t(33600));
        QVERIFY(rms(samples) > .01);
        PcmDecoder seek(url, 100);
        QTRY_VERIFY_WITH_TIMEOUT(seek.info().eof, 3000);
        QVERIFY2(seek.info().error.isEmpty(), qPrintable(seek.info().error));
        QCOMPARE(seek.available(), size_t(12000));
    }
    void capturedOutputClockDefersTrackIdentity() {
        QTemporaryDir dir;
        QVERIFY(wav(dir.filePath("a.wav"), 48000, wave(2048, 48000)));
        QVERIFY(wav(dir.filePath("b.wav"), 48000, wave(2048, 48000, 997, .25, 2048)));
        auto a = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("a.wav")));
        auto b = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("b.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(a->info().eof && b->info().eof, 3000);
        PcmRenderer renderer(48000, a);
        renderer.preload(b, {b->source, 42, TransitionStrategy::Gapless, 0});
        renderer.authorize(42);
        PcmDsp dsp(48000, PcmDsp::LatencyOutput::IncludePriming);
        PcmOutputClock clock;
        const auto delay = qint64(dsp.latencyFrames());
        QCOMPARE(delay, qint64(192));
        clock.reset(delay);
        std::vector<float> captured;
        renderer.finishAfterCurrent();
        while (!renderer.finished()) {
            auto pcm = renderer.render(511);
            const auto output = dsp.processInPlace(pcm);
            captured.insert(captured.end(), output.begin(), output.end());
            auto events = renderer.takeBoundaries();
            for (const auto &event : events)
                if (event.token)
                    renderer.finishAfterCurrent();
            clock.append(std::move(events));
        }
        auto tail = dsp.drain();
        captured.insert(captured.end(), tail.begin(), tail.end());
        QCOMPARE(captured.size(), size_t((4096 + delay) * 2));
        QVERIFY(std::all_of(captured.begin(), captured.begin() + 2 * delay, [](float sample) { return sample == 0; }));
        QCOMPARE(clock.mediaFrame(delay - 1), qint64(0));
        QCOMPARE(clock.mediaFrame(delay + 1), qint64(1));
        QVERIFY(clock.advance(0).empty());
        QVERIFY(clock.advance(2047 + delay).empty());
        auto started = clock.advance(2048 + delay);
        QCOMPARE(started.size(), size_t(2));
        QCOMPARE(started.front().token, quint64(42));
        QCOMPARE(started.front().frame, qint64(2048));
        QVERIFY(clock.advance(1000).empty()); // A paused/backward device clock cannot replay a boundary.
        QVERIFY(clock.advance(4095 + delay).empty());
        auto ended = clock.advance(4096 + delay);
        QCOMPARE(ended.size(), size_t(1));
        QVERIFY(ended.front().ended);
    }
    void nativeDecodeAndSeek() {
        QTemporaryDir dir;
        const auto samples = wave(48000, 48000);
        QVERIFY(wav(dir.filePath("wave.wav"), 48000, samples));
        PcmDecoder decoder(QUrl::fromLocalFile(dir.filePath("wave.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(decoder.info().eof, 3000);
        QVERIFY2(decoder.info().error.isEmpty(), qPrintable(decoder.info().error));
        QCOMPARE(decoder.available(), size_t(48000));
        std::vector<float> decoded(samples.size());
        QCOMPARE(decoder.read(decoded.data(), 48000), size_t(48000));
        QVERIFY(decoded == samples);
        auto seek = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("wave.wav")), 500);
        QTRY_VERIFY_WITH_TIMEOUT(seek->info().eof, 3000);
        PcmRenderer renderer(48000, seek);
        const auto tail = render(renderer);
        QCOMPARE(tail.size(), size_t(24000 * 2));
        QVERIFY(std::equal(tail.begin(), tail.end(), samples.begin() + 48000));
    }
    void continuousResampling_data() {
        QTest::addColumn<int>("inputRate");
        QTest::newRow("native") << 48000;
        QTest::newRow("fractional") << 44100;
        QTest::newRow("upsample") << 32000;
    }
    void continuousResampling() {
        QFETCH(int, inputRate);
        QTemporaryDir dir;
        const int split = inputRate / 3 + 7;
        const auto all = wave(inputRate + 133, inputRate);
        const std::vector<float> a(all.begin(), all.begin() + split * 2), b(all.begin() + split * 2, all.end());
        QVERIFY(wav(dir.filePath("a.wav"), inputRate, a));
        QVERIFY(wav(dir.filePath("b.wav"), inputRate, b));
        QVERIFY(wav(dir.filePath("all.wav"), inputRate, all));
        auto first = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("a.wav")));
        auto next = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("b.wav")));
        auto full = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("all.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(first->info().eof && next->info().eof && full->info().eof, 3000);
        PcmRenderer joined(48000, first), reference(48000, full);
        joined.preload(next, {next->source, 81, TransitionStrategy::Gapless, 0});
        joined.authorize(81);
        std::vector<PcmBoundary> events;
        const auto actual = render(joined, &events), expected = render(reference);
        QCOMPARE(actual.size(), expected.size());
        double error = 0;
        for (size_t i = 0; i < expected.size(); ++i)
            error = std::max(error, std::abs(double(actual[i]) - expected[i]));
        QVERIFY2(error < 1e-6, qPrintable(QString::number(error, 'g', 10)));
        const auto boundary =
            std::find_if(events.begin(), events.end(), [](const auto &event) { return event.token == 81; });
        QVERIFY(boundary != events.end());
        QCOMPARE(boundary->frame, qint64(std::llround(double(split) * 48000 / inputRate)));
    }
    void threeShortTracksPreserveResamplerState() {
        QTemporaryDir dir;
        constexpr int rate = 44100, count = 3007;
        const auto whole = wave(count * 3, rate);
        std::array<std::shared_ptr<PcmDecoder>, 3> tracks;
        for (int i = 0; i < 3; ++i) {
            const auto path = dir.filePath(QString::number(i) + ".wav");
            QVERIFY(wav(path, rate, {whole.begin() + i * count * 2, whole.begin() + (i + 1) * count * 2}));
            tracks[size_t(i)] = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(path));
        }
        QVERIFY(wav(dir.filePath("whole.wav"), rate, whole));
        auto full = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("whole.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(
            tracks[0]->info().eof && tracks[1]->info().eof && tracks[2]->info().eof && full->info().eof, 3000);
        PcmRenderer renderer(48000, tracks[0]), reference(48000, full);
        renderer.preload(tracks[1], {tracks[1]->source, 1, TransitionStrategy::Gapless, 0});
        renderer.authorize(1);
        std::vector<float> actual;
        QElapsedTimer timer;
        timer.start();
        while (!renderer.finished() && timer.elapsed() < 3000) {
            auto pcm = renderer.render(257);
            actual.insert(actual.end(), pcm.begin(), pcm.end());
            for (const auto &boundary : renderer.takeBoundaries()) {
                if (boundary.token == 1) {
                    renderer.preload(tracks[2], {tracks[2]->source, 2, TransitionStrategy::Gapless, 0});
                    renderer.authorize(2);
                } else if (boundary.token == 2)
                    renderer.finishAfterCurrent();
            }
        }
        QVERIFY(renderer.finished());
        const auto expected = render(reference);
        QCOMPARE(actual.size(), expected.size());
        for (size_t i = 0; i < actual.size(); ++i)
            QVERIFY(std::abs(actual[i] - expected[i]) < 1e-6);
    }
    void differentRatesAndMonoLayoutHaveNoExtraFrames() {
        QTemporaryDir dir;
        QVERIFY(wav(dir.filePath("stereo.wav"), 44100, wave(11025, 44100)));
        const auto stereo = wave(4800, 48000);
        std::vector<float> mono;
        for (size_t i = 0; i < stereo.size(); i += 2)
            mono.push_back(stereo[i]);
        QVERIFY(wav(dir.filePath("mono.wav"), 48000, mono, 1));
        auto a = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("stereo.wav")));
        auto b = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("mono.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(a->info().eof && b->info().eof, 3000);
        PcmRenderer renderer(48000, a);
        renderer.preload(b, {b->source, 8, TransitionStrategy::Gapless, 0});
        renderer.authorize(8);
        std::vector<PcmBoundary> boundaries;
        const auto samples = render(renderer, &boundaries);
        QCOMPARE(samples.size(), size_t((12000 + 4800) * 2));
        const auto boundary =
            std::find_if(boundaries.begin(), boundaries.end(), [](const auto &event) { return event.token == 8; });
        QVERIFY(boundary != boundaries.end());
        QCOMPARE(boundary->frame, qint64(12000));
        QVERIFY(rms(std::span(samples).subspan(24000)) > .05);
    }
    void crossfadeAndShortTracks() {
        QTemporaryDir dir;
        std::vector<float> first(48000, .5f), next(48000, .5f);
        QVERIFY(wav(dir.filePath("a.wav"), 48000, first));
        QVERIFY(wav(dir.filePath("b.wav"), 48000, next));
        auto a = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("a.wav")));
        auto b = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("b.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(a->info().eof && b->info().eof, 3000);
        PcmRenderer renderer(48000, a);
        renderer.preload(b, {b->source, 19, TransitionStrategy::Crossfade, 12});
        renderer.authorize(19);
        std::vector<PcmBoundary> boundaries;
        const auto samples = render(renderer, &boundaries);
        QCOMPARE(samples.size(), size_t((24000 * 2 - 12000) * 2));
        const auto boundary =
            std::find_if(boundaries.begin(), boundaries.end(), [](const auto &event) { return event.token == 19; });
        QVERIFY(boundary != boundaries.end());
        QCOMPARE(boundary->frame, qint64(12001));
        QCOMPARE(samples[12000 * 2], .5f);
        QVERIFY(std::abs(samples[18000 * 2] - float(std::sqrt(.5))) < .0001);
        QCOMPARE(samples[24000 * 2], .5f);
    }
    void failedPreloadPreservesCurrentAndCancelUnblocksDecoder() {
        QTemporaryDir dir;
        const auto original = wave(12000, 48000);
        QVERIFY(wav(dir.filePath("ok.wav"), 48000, original));
        auto a = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("ok.wav")));
        auto bad = std::make_shared<PcmDecoder>(QUrl::fromLocalFile(dir.filePath("absent.wav")));
        QTRY_VERIFY_WITH_TIMEOUT(a->info().eof && bad->info().eof, 3000);
        PcmRenderer renderer(48000, a);
        renderer.preload(bad, {bad->source, 1, TransitionStrategy::Gapless, 0});
        renderer.authorize(1);
        QCOMPARE(render(renderer), original);
        const auto big = wave(48000 * 3, 48000);
        QVERIFY(wav(dir.filePath("big.wav"), 48000, big));
        QElapsedTimer timer;
        timer.start();
        {
            PcmDecoder bounded(QUrl::fromLocalFile(dir.filePath("big.wav")), 0, 32768);
            QTRY_VERIFY_WITH_TIMEOUT(bounded.available() > 0, 3000);
            bounded.cancel();
        }
        QVERIFY(timer.elapsed() < 3000);
    }
    void dspResponseBypassAndLimiter() {
        PcmDsp dsp(48000);
        QVERIFY2(dsp.error().isEmpty(), qPrintable(dsp.error()));
        EqualizerSettings eq;
        eq.enabled = true;
        eq.autoHeadroom = false;
        eq.gains[17] = 6;
        dsp.setSettings(eq);
        const auto input = wave(48000, 48000, 1000, .05);
        auto boosted = dsp.process(input);
        QVERIFY2(dsp.error().isEmpty(), qPrintable(dsp.error()));
        QVERIFY(boosted.size() > 40000);
        const double gain =
            20 * std::log10(rms(std::span(boosted).subspan(10000)) / rms(std::span(input).subspan(10000)));
        QVERIFY2(std::abs(gain - 6) < .25, qPrintable(QString::number(gain)));
        eq.enabled = false;
        dsp.setSettings(eq);
        auto bypassed = dsp.process(input);
        QVERIFY(std::abs(20 * std::log10(rms(std::span(bypassed).subspan(10000)) /
                                         rms(std::span(input).subspan(10000)))) < .1);
        auto loud = wave(12000, 48000, 1000, 2);
        auto limited = dsp.process(loud);
        auto tail = dsp.finish();
        limited.insert(limited.end(), tail.begin(), tail.end());
        for (float sample : limited)
            QVERIFY(std::isfinite(sample) && std::abs(sample) <= 1.00001f);
        QCOMPARE(boosted.size() + bypassed.size() + limited.size(), input.size() * 2 + loud.size());
    }
    void strictAlbumPolicyAndSettings() {
        SongMetadata a, b;
        a.album = b.album = "Album";
        a.albumArtist = b.albumArtist = "Artist";
        a.trackNumber = 1;
        b.trackNumber = 2;
        QCOMPARE(transitionStrategyFor(a, b, PlaybackMode::Sequential, false, 5), TransitionStrategy::Gapless);
        QCOMPARE(transitionStrategyFor(a, b, PlaybackMode::Shuffle, false, 5), TransitionStrategy::Crossfade);
        QCOMPARE(transitionStrategyFor(a, b, PlaybackMode::Sequential, true, 5), TransitionStrategy::Crossfade);
        b.trackNumber = 0;
        QCOMPARE(transitionStrategyFor(a, b, PlaybackMode::Sequential, false, 5), TransitionStrategy::Crossfade);
        auto settings = parseAudioSettings(
            {{"equalizer", QJsonObject{{"preset", "bass"}, {"enabled", true}}}, {"crossfade_seconds", 5}});
        QVERIFY(settings);
        QCOMPARE(settings.value().equalizer.gains.size(), size_t(31));
        QCOMPARE(settings.value().equalizer.gains[0], 6.0);
        QVERIFY(!parseAudioSettings({{"crossfade_seconds", 13}}));
        QVERIFY(!parseAudioSettings({{"equalizer", QJsonObject{{"gains", QJsonArray{1, 2}}}}}));
        QVERIFY(!parseAudioSettings({{"equalizer", QJsonObject{{"gains", QJsonArray{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}}}}}));
        QJsonArray tooMany;
        for (int i = 0; i < 32; ++i)
            tooMany.append(0);
        QVERIFY(!parseAudioSettings({{"equalizer", QJsonObject{{"gains", tooMany}}}}));
        const auto legacy = parseAudioSettings({{"equalizer", QJsonObject{
            {"gains", QJsonArray{6, 4, 2, 0, -2, 3, 1, -1, 4, -3}}}}});
        QVERIFY(legacy);
        QCOMPARE(legacy.value().equalizer.gains[2], 6.0);
        QVERIFY(std::abs(legacy.value().equalizer.gains[17] - 3.0) < 1e-12);
        QCOMPARE(legacy.value().equalizer.gains[30], -3.0);
        QVERIFY(!parseAudioSettings({{"equalizer", QJsonObject{
            {"gains", QJsonArray{13, 0, 0, 0, 0, 0, 0, 0, 0, 0}}}}}));
        QJsonArray legacy24;
        for (int i = 0; i < 24; ++i)
            legacy24.append(i == 13 ? 4.5 : 0.0);
        const auto migrated24 = parseAudioSettings({{"equalizer", QJsonObject{{"gains", legacy24}}}});
        QVERIFY(migrated24);
        QVERIFY(std::abs(migrated24.value().equalizer.gains[17] - 4.5) < 1e-12);
        const auto harman = parseAudioSettings({{"equalizer", QJsonObject{{"preset", "harman_2018"}}}});
        QVERIFY(harman);
        QVERIFY(harman.value().equalizer.gains == equalizerPreset("harman_2018"));
        const auto anime = parseAudioSettings({{"equalizer", QJsonObject{{"preset", "anime"}}}});
        QVERIFY(anime);
        QVERIFY(anime.value().equalizer.gains == equalizerPreset("anime"));
        QVERIFY(!parseAudioSettings({{"equalizer", QJsonObject{{"preset", "nonexistent"}}}}));
        auto config = settings.value();
        config.equalizer.preampDb = std::numeric_limits<double>::quiet_NaN();
        QVERIFY(!validateAudioSettings(config));
        QCOMPARE(parseAudioSettings(audioSettingsJson(settings.value())).value(), settings.value());
    }
    void engineCommitsOnlyAtBoundaryAndRollsBackStorageFailure() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("queue.db"));
        QVERIFY(store.isReady());
        const auto song = store.getOrCreateSong("same", "/music/test.wav");
        QVERIFY(song);
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio audio;
        PlayerEngine player(audio, queue);
        PlayerQueue items;
        const int first = items.add("/music/a.wav", *song), second = items.add("/music/b.wav", *song);
        items.setCurrentIndex(0);
        QSignalSpy counted(&player, &PlayerEngine::songStarted);
        QVERIFY(player.replaceQueue(items));
        QCOMPARE(counted.size(), 1);
        QVERIFY(audio.preloading);
        QCOMPARE(player.snapshot().song->id, first);
        QCOMPARE(store.loadQueue().currentIndex, 0);
        const int loads = audio.loads, stops = audio.stops;
        audio.start();
        QCOMPARE(player.snapshot().song->id, second);
        QCOMPARE(store.loadQueue().currentIndex, 1);
        QCOMPARE(audio.loads, loads);
        QCOMPARE(audio.stops, stops);
        QCOMPARE(counted.size(), 2);
        QVERIFY(player.setPlaybackMode(PlaybackMode::RepeatAll));
        QVERIFY(audio.preloading);
        QSqlQuery query(store.db.database());
        QVERIFY(query.exec(
            "CREATE TRIGGER reject_navigation BEFORE DELETE ON queue_items BEGIN SELECT RAISE(FAIL, 'blocked'); END"));
        QSignalSpy errors(&player, &PlayerEngine::errorOccurred);
        audio.start();
        QCOMPARE(player.snapshot().song->id, second);
        QCOMPARE(store.loadQueue().currentIndex, 1);
        QCOMPARE(counted.size(), 2);
        QCOMPARE(errors.size(), 1);
        QVERIFY(player.snapshot().state == PlayerState::Error);
    }
    void asyncPreloadCancellationAndLeases() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("remote.db"));
        SongMetadata a;
        a.providerId = "fixture/music";
        a.providerTrackId = "a";
        a.customTitle = "A";
        SongMetadata b = a;
        b.providerTrackId = "b";
        const auto first = store.songRepo.getOrCreateRemote(a), next = store.songRepo.getOrCreateRemote(b);
        QVERIFY(first);
        QVERIFY(next);
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        DeferredResolver resolver;
        TransitionAudio audio;
        PlayerEngine player(audio, queue);
        player.setSourceResolver(&resolver);
        PlayerQueue items;
        items.add("", *first);
        items.add("", *next);
        items.setCurrentIndex(0);
        QVERIFY(player.replaceQueue(items));
        QCOMPARE(resolver.pending.size(), size_t(1));
        const QUrl active("http://127.0.0.1/active"), stale("http://127.0.0.1/stale"),
            replacement("http://127.0.0.1/new");
        resolver.complete(0, active);
        QCOMPARE(resolver.pending.size(), size_t(2));
        QVERIFY(player.next());
        QCOMPARE(resolver.pending.size(), size_t(3));
        resolver.complete(1, stale);
        QVERIFY(resolver.released.contains(stale));
        QVERIFY(!audio.preloading);
        resolver.complete(2, replacement);
        QCOMPARE(audio.source(), replacement);
        QCOMPARE(player.snapshot().song->metadata.id, next->id);
        player.shutdown();
        QVERIFY(resolver.released.contains(active));
        QVERIFY(resolver.released.contains(replacement));
    }
    void repeatOneUsesNewTokensAndRetiresAfterTail() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("repeat.db"));
        SongMetadata remote;
        remote.providerId = "fixture/music";
        remote.providerTrackId = "repeat";
        const auto song = store.songRepo.getOrCreateRemote(remote);
        QVERIFY(song);
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        DeferredResolver resolver;
        TransitionAudio audio;
        PlayerEngine player(audio, queue, std::make_unique<ShuffleBagStrategy>(), PlaybackMode::RepeatOne);
        player.setSourceResolver(&resolver);
        PlayerQueue items;
        const int id = items.add("", *song);
        items.setCurrentIndex(0);
        QSignalSpy starts(&player, &PlayerEngine::songStarted);
        QVERIFY(player.replaceQueue(items));
        const QUrl current("http://127.0.0.1/current"), incoming("http://127.0.0.1/incoming");
        resolver.complete(0, current);
        resolver.complete(1, incoming);
        const auto firstToken = audio.request.token;
        QCOMPARE(audio.request.strategy, TransitionStrategy::Gapless);
        audio.start();
        QCOMPARE(player.snapshot().song->id, id);
        QCOMPARE(starts.size(), 2);
        QVERIFY(!resolver.released.contains(current));
        emit audio.sourceReleased(current);
        QVERIFY(resolver.released.contains(current));
        QCOMPARE(resolver.pending.size(), size_t(3));
        resolver.complete(2, QUrl("http://127.0.0.1/third"));
        QVERIFY(audio.request.token != firstToken);
        player.shutdown();
    }
    void pausedModeChangeAndTopologyInvalidateReservation() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("mode.db"));
        const auto song = store.getOrCreateSong("same", "/music/test.wav");
        QVERIFY(song);
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio audio;
        PlayerEngine player(audio, queue);
        PlayerQueue items;
        items.add("/music/a.wav", *song);
        items.add("/music/b.wav", *song);
        items.setCurrentIndex(0);
        QVERIFY(player.replaceQueue(items));
        QVERIFY(audio.preloading);
        const auto token = audio.request.token;
        auto changed = queue.queue();
        changed.add("/music/c.wav", *song);
        QVERIFY(queue.commit(changed));
        QVERIFY(audio.request.token != token);
        QVERIFY(audio.preloading);
        QVERIFY(player.pause());
        QVERIFY(player.setPlaybackMode(PlaybackMode::RepeatOne));
        QVERIFY(!audio.preloading);
        QVERIFY(player.play());
        QVERIFY(audio.preloading);
        QCOMPARE(audio.request.source, audio.source());
        const int loads = audio.loads;
        emit audio.nextFailed(audio.request.token, "failed preload");
        QCOMPARE(audio.loads, loads);
        QCOMPARE(queue.queue().size(), 3);
        QCOMPARE(player.snapshot().song->id, items.at(0).id);
    }
    void outputDisconnectClearsReservationWithoutResuming() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("devices.db"));
        const auto song = store.getOrCreateSong("same", "/music/test.wav");
        QVERIFY(song);
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio audio;
        PlayerEngine player(audio, queue);
        PlayerQueue items;
        items.add("/music/a.wav", *song);
        items.add("/music/b.wav", *song);
        items.setCurrentIndex(0);
        QVERIFY(player.replaceQueue(items));
        QVERIFY(audio.preloading);
        audio.setDevices({});
        QVERIFY(!audio.preloading);
        QVERIFY(!player.playing());
        audio.setDevices({{"c3BlYWtlcg==", "Speaker", true}});
        audio.setAudioOutput("c3BlYWtlcg==");
        QVERIFY(!player.playing());
        QVERIFY(player.play());
        QVERIFY(audio.preloading);
    }
    void parametricMigrationPreviewsAndApoPresets() {
        const auto original = parseAudioSettings({{"equalizer", QJsonObject{
            {"enabled", true}, {"auto_headroom", true}, {"preamp_db", -2.5},
            {"gains", QJsonArray{1, 1.5, 2, 2.5, 3, 3.5, 4, 2, 0, -0.5, -1, -1.5, -2, -2.5, -3, -1, 0, 1, 2, 1.5, 1, 0.5, 0, -0.5, -1, 0, 0.5, 1, 1.5, 2, 0}}}}});
        QVERIFY(original);
        const auto &legacy = original.value();
        QVERIFY(!audioSettingsJson(legacy).value("equalizer").toObject().contains("mode"));
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("eq.sqlite3"));
        TransitionAudio playback;
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        PlayerEngine player(playback, queue);
        AudioSettings saved;
        int saves = 0;
        bool allowSave = true;
        AudioSettingsService service(playback, player, legacy, [&](const AudioSettings &settings) {
            if (!allowSave) return false;
            ++saves;
            saved = settings;
            return true;
        });

        auto promoted = legacy;
        promoted.equalizer.parametricMode = true;
        QVERIFY(service.update(promoted));
        const auto migrated = service.settings();
        QVERIFY(migrated.equalizer.parametric);
        QCOMPARE(migrated.equalizer.parametric->preset.bands.size(), size_t(31));
        QCOMPARE(migrated.equalizer.parametric->preset.bands[6].filter.gainDb, 4.);
        QCOMPARE(migrated.equalizer.parametric->preset.preampDb, -2.5);
        QVERIFY(migrated.equalizer.parametric->autoHeadroom);
        QCOMPARE(saves, 1);

        auto audition = migrated;
        audition.equalizer.parametric->preset.bands[0].filter.frequencyHz = 67.25;
        QVERIFY(service.previewEqualizer(audition.equalizer));
        QVERIFY(playback.currentEq == audition.equalizer);
        QVERIFY(service.settings() == migrated);
        QCOMPARE(saves, 1);
        QTRY_VERIFY_WITH_TIMEOUT(playback.currentEq == migrated.equalizer, 1500);
        QVERIFY(service.previewEqualizer(audition.equalizer));
        allowSave = false;
        QVERIFY(!service.update(audition));
        QVERIFY(playback.currentEq == migrated.equalizer);
        QVERIFY(service.settings() == migrated);
        allowSave = true;

        const auto first = service.importEqPreset("Headphones", "Preamp: -3 dB\nFilter 1: ON PK Fc 100 Hz Gain 4 dB Q 1\nInclude: x.txt");
        QVERIFY(first);
        QCOMPARE(first.value().report.unsupported, size_t(1));
        const auto second = service.importEqPreset("headphones", "Preamp: -4 dB\nFilter: OFF HPQ Fc 25 Hz Q 0.7");
        QVERIFY(second);
        QCOMPARE(second.value().name, QString("headphones (2)"));
        QCOMPARE(service.settings().eqPresets[0].preset.preampDb, -3.);
        QVERIFY(!service.settings().equalizer.parametric->autoHeadroom);
        const auto roundTrip = parseAudioSettings(audioSettingsJson(saved));
        QVERIFY(roundTrip && roundTrip.value() == saved);
        const auto exported = audio::parseApoPreset(service.exportEqPreset().toStdString());
        QVERIFY(exported.preset == saved.equalizer.parametric->preset);
        QVERIFY(service.loadEqPreset("Headphones"));
        QVERIFY(service.removeEqPreset("headphones (2)"));
        QVERIFY(!service.saveEqPreset("   "));
        const auto savedOne = service.saveEqPreset("My Vocal");
        QVERIFY(savedOne && savedOne.value() == QString("My Vocal"));
        const auto savedDup = service.saveEqPreset("my vocal", false);
        QVERIFY(savedDup && savedDup.value() == QString("my vocal (2)"));
        QCOMPARE(service.settings().eqPresets.size(), size_t(3));
        auto modified = service.settings();
        modified.equalizer.parametric->preset.preampDb = -1.5;
        QVERIFY(service.update(modified));
        const auto savedOverwrite = service.saveEqPreset("my vocal", true);
        QVERIFY(savedOverwrite && savedOverwrite.value() == QString("My Vocal"));
        QCOMPARE(service.settings().eqPresets.size(), size_t(3));
        QCOMPARE(service.settings().eqPresets[1].preset.preampDb, -1.5);
        const auto basic = parseAudioSettings({{"equalizer", QJsonObject{{"mode", "basic"}}}}, service.settings());
        QVERIFY(basic);
        QVERIFY(service.update(basic.value()));
        QVERIFY(playback.currentEq.gains == legacy.equalizer.gains);
        QCOMPARE(playback.currentEq.preampDb, legacy.equalizer.preampDb);
        QVERIFY(playback.currentEq.parametric);
    }
    void dspRackSettingsRoundTripAndRollback() {
        const auto legacy = parseAudioSettings({{"equalizer", QJsonObject{{"enabled", true}, {"preamp_db", -2}}}});
        QVERIFY(legacy);
        QVERIFY(legacy.value().effectsRack == audio::EffectsRackSettings{});
        const QJsonArray order{"channel_matrix", "compressor", "equalizer", "crossfeed", "stereo_field"};
        const QJsonObject effects{{"order", order},
                                  {"compressor", QJsonObject{{"enabled", true}, {"threshold_db", -24.5}, {"ratio", 4}}},
                                  {"crossfeed", QJsonObject{{"enabled", true}, {"amount", .6}, {"cutoff_hz", 900}}},
                                  {"stereo_field", QJsonObject{{"enabled", true}, {"width", 1.4}, {"side_db", -2}}},
                                  {"channel_matrix", QJsonObject{{"enabled", true}, {"swap", true}, {"mute_l", true}}}};
        const auto edited = parseAudioSettings({{"effects", effects}}, legacy.value());
        QVERIFY(edited);
        QVERIFY(edited.value().equalizer == legacy.value().equalizer);
        QCOMPARE(edited.value().effectsRack.effects.compressor.thresholdDb, -24.5);
        QCOMPARE(edited.value().effectsRack.effects.compressor.attackMs, 10.);
        QCOMPARE(edited.value().effectsRack.order.front(), audio::RackEffect::ChannelMatrix);
        const auto saved = audioSettingsJson(edited.value());
        const auto reloaded = parseAudioSettings(saved);
        QVERIFY(reloaded && reloaded.value() == edited.value());
        auto migrated = order;
        migrated.append("convolution");
        QCOMPARE(saved.value("effects").toObject().value("order").toArray(), migrated);

        for (const auto &bad : {QJsonObject{{"order", QJsonArray{"equalizer"}}},
                                QJsonObject{{"order", QJsonArray{"compressor", "compressor", "equalizer", "crossfeed", "stereo_field"}}},
                                QJsonObject{{"compressor", QJsonObject{{"mix", 2}}}},
                                QJsonObject{{"crossfeed", QJsonObject{{"cutoff", 700}}}},
                                QJsonObject{{"compressor_enabled", true}},
                                QJsonObject{{"channel_matrix", QJsonObject{{"enabled", 1}}}}}) {
            QVERIFY(!parseAudioSettings({{"effects", bad}}, edited.value()));
        }

        QTemporaryDir directory;
        StoreFixture store(directory.filePath("rack.db"));
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio playback;
        PlayerEngine player(playback, queue);
        AudioSettings persisted;
        bool allowSave = false;
        AudioSettingsService service(playback, player, legacy.value(), [&](const AudioSettings &settings) {
            if (!allowSave)
                return false;
            persisted = settings;
            return true;
        });
        QVERIFY(!service.update(edited.value()));
        QVERIFY(playback.currentRack == legacy.value().effectsRack && service.settings() == legacy.value());
        allowSave = true;
        QVERIFY(service.update(edited.value()));
        QVERIFY(playback.currentRack == edited.value().effectsRack);
        QVERIFY(persisted == edited.value());
        const auto partial = parseAudioSettings({{"effects", QJsonObject{{"stereo_field", QJsonObject{{"width", .75}}}}}},
                                                service.settings());
        QVERIFY(partial);
        QCOMPARE(partial.value().effectsRack.effects.stereoField.width, .75);
        QVERIFY(partial.value().effectsRack.effects.channelMatrix == persisted.effectsRack.effects.channelMatrix);
        QVERIFY(partial.value().effectsRack.order == persisted.effectsRack.order);
    }
    void extensionDspPreferencesPersistAndFollowCatalogue() {
        QTemporaryDir directory;
        StoreFixture store(directory.filePath("extension-dsp.db"));
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio playback;
        PlayerEngine player(playback, queue);
        bool saving = true;
        AudioSettings persisted;
        AudioSettingsService service(playback, player, {}, [&](const AudioSettings &settings) {
            if (saving)
                persisted = settings;
            return saving;
        });
        const auto lane = std::make_shared<audio::ExtensionDspLane>(std::make_unique<PipelineDspNode>());
        const QString id = "test.dsp/gain";
        const ExtensionDspDefinition node{id, "Gain", 4, {{"gain", "Gain", 0, 2, 1}}, true, lane};
        service.setExtensionDspCatalogue({node});
        auto &binding = playback.extensionProgram.bindings[3];
        QVERIFY(!binding.enabled);
        QVERIFY(!service.updateExtensionDsp(id, true, {{"gain", 999}}));
        saving = false;
        QVERIFY(!service.updateExtensionDsp(id, true, {{"gain", 1.5}}));
        QVERIFY(!binding.enabled && binding.parameters.values.front() == 1.f);
        saving = true;
        QVERIFY(service.updateExtensionDsp(id, true, {{"gain", 1.5}}));
        QVERIFY(binding.enabled && binding.parameters.values.front() == 1.5f);
        auto order = service.extensionDspStatus().value("order").toStringList();
        QCOMPARE(order.takeLast(), id);
        order.insert(1, id);
        QVERIFY(service.reorderExtensionDsp(order));
        QVERIFY(playback.extensionProgram.order && (*playback.extensionProgram.order)[1] == 4);
        const auto restored = parseAudioSettings(audioSettingsJson(persisted));
        QVERIFY(restored && restored.value() == persisted);
        service.setExtensionDspCatalogue({});
        QVERIFY(!binding.lane && !playback.extensionProgram.order);
        auto newSlot = node;
        newSlot.slot = 7;
        service.setExtensionDspCatalogue({newSlot});
        const auto &reinstalled = playback.extensionProgram.bindings[6];
        QVERIFY(reinstalled.enabled && reinstalled.parameters.values.front() == 1.5f);
        QVERIFY(playback.extensionProgram.order && (*playback.extensionProgram.order)[1] == 7);
    }

    void convolutionSettingsApplyAsynchronouslyAndKeepPreviousIrOnFailure() {
        constexpr int rate = 44100;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto ir = dir.filePath("impulse.wav"), broken = dir.filePath("bad.wav");
        const auto slow = dir.filePath("slow.wav"), program = dir.filePath("program.wav");
        QVERIFY(wav(ir, rate, {.25f}, 1));
        QVERIFY(wav(slow, rate, {.5f}, 1));
        QFile badFile(broken);
        QVERIFY(badFile.open(QIODevice::WriteOnly));
        QCOMPARE(badFile.write("bad"), 3);
        badFile.close();
        QVERIFY(wav(program, rate, std::vector<float>(rate * 8, .4f)));
        auto device = std::make_unique<CallbackTestOutput>(rate);
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, "DAC", 48000, true});
        StoreFixture store(dir.filePath("convolution.db"));
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        PlayerEngine player(backend, queue);
        AudioSettings saved;
        bool allowSave = true;
        int saves = 0;
        auto *controlThread = QThread::currentThread();
        std::atomic<bool> onControlThread = false, slowStarted = false;
        AudioSettingsService service(backend, player, {}, [&](const AudioSettings &next) {
            ++saves;
            if (!allowSave)
                return false;
            saved = next;
            return true;
        }, [&](const ConvolutionSettings &next, int sampleRate, std::stop_token stop) {
            if (QThread::currentThread() == controlThread)
                onControlThread.store(true);
            if (next.path == slow) {
                slowStarted.store(true);
                while (!stop.stop_requested())
                    QTest::qSleep(1);
            }
            return loadImpulseFile(next, sampleRate, stop);
        });

        const auto patch = parseConvolutionSettings({{"path", ir}, {"normalize", false}, {"enabled", true}}, {});
        QVERIFY(patch);
        QVERIFY(!parseConvolutionSettings({{"path", "relative.wav"}}, {}));
        QVERIFY(!parseConvolutionSettings({{"path", "https://example.invalid/ir.wav"}}, {}));
        QVERIFY(!parseConvolutionSettings({{"mix", 1.01}}, patch.value()));
        QVERIFY(!parseConvolutionSettings({{"trim_db", -24.01}}, patch.value()));
        QVERIFY(!parseConvolutionSettings({{"normalize", 1}}, patch.value()));
        std::optional<Result<void>> completed;
        const auto record = [&](Result<void> result) { completed = result; };
        service.updateConvolution(patch.value(), true, record);
        QCOMPARE(service.convolutionStatus().state, "loading");
        QVERIFY(!completed && service.settings().convolution.path.isEmpty());
        QTRY_VERIFY(completed.has_value());
        QVERIFY(*completed && !onControlThread.load());
        QCOMPARE(service.convolutionStatus().state, "ready");
        QCOMPARE(service.convolutionStatus().sampleRate, 48000);
        QVERIFY(saved.convolution == patch.value());
        QCOMPARE(parseAudioSettings(audioSettingsJson(saved)).value(), saved);

        backend.setVolume(1);
        backend.setSource(QUrl::fromLocalFile(program));
        backend.play();
        QTRY_COMPARE(output->generation(), 1);
        QTRY_VERIFY(service.convolutionStatus().sampleRate == rate && backend.signalPath().dspActive());
        QCOMPARE(service.convolutionStatus().taps, 1u);
        QCOMPARE(service.convolutionStatus().channels, 1u);
        std::array<float, 480 * 2> buffer{};
        for (int i = 0; i < 12; ++i) {
            QVERIFY(output->pull(buffer));
            QTest::qWait(3);
        }
        QVERIFY(std::abs(buffer.back() - .1f) < 1e-6);
        const auto json = audioSignalPathJson(backend.signalPath());
        const auto rack = json.value("rack").toObject();
        QCOMPARE(rack.value("order").toArray(), QJsonArray{"convolution"});
        const auto convolution = rack.value("modules").toObject().value("convolution").toObject();
        QCOMPARE(convolution.value("latency_frames").toInt(-1), 0);
        QCOMPARE(convolution.value("taps").toInt(), 1);
        QCOMPARE(saves, 1); // Rate adaptation does not persist again or reopen the device.

        auto next = patch.value();
        next.path = broken;
        completed.reset();
        service.updateConvolution(next, true, record);
        QTRY_VERIFY(completed.has_value());
        QVERIFY(!*completed);
        QCOMPARE(completed->error().message, "convolution_invalid_wave");
        QCOMPARE(service.convolutionStatus().error, "convolution_invalid_wave");
        QVERIFY(service.settings().convolution == saved.convolution && backend.signalPath().dspActive());
        QVERIFY(output->pull(buffer));
        QVERIFY(std::abs(buffer.back() - .1f) < 1e-6);

        next = patch.value();
        next.trimDb = -6;
        allowSave = false;
        completed.reset();
        service.updateConvolution(next, false, record);
        QTRY_VERIFY(completed.has_value());
        QVERIFY(!*completed);
        QCOMPARE(completed->error().message, "convolution_save_failed");
        QCOMPARE(service.settings().convolution.trimDb, 0.);
        QVERIFY(backend.signalPath().dspActive());

        allowSave = true;
        next.path = slow;
        int cancelled = 0;
        service.updateConvolution(next, true, [&](Result<void> result) {
            if (!result && result.error().code == ErrorCode::Cancelled)
                ++cancelled;
        });
        QTRY_VERIFY(slowStarted.load());
        const auto clear = parseConvolutionSettings({{"path", ""}}, service.settings().convolution);
        QVERIFY(clear && !clear.value().enabled);
        completed.reset();
        service.updateConvolution(clear.value(), true, record);
        QVERIFY(completed && *completed);
        QCOMPARE(cancelled, 1);
        QTRY_VERIFY(!backend.signalPath().dspActive());
        QCOMPARE(service.convolutionStatus().state, "empty");
        QTest::qWait(15);
        QCOMPARE(cancelled, 1);
        QVERIFY(saved.convolution.path.isEmpty());
        QCOMPARE(output->generation(), 1);
    }

    void convolutionTailKeepsPlaybackPositionAtMediaEnd() {
        constexpr int rate = 48000;
        QTemporaryDir dir;
        const auto ir = dir.filePath("delayed.wav"), source = dir.filePath("short.wav");
        std::vector<float> impulse(4801);
        impulse.back() = .5f;
        QVERIFY(wav(ir, rate, impulse, 1));
        QVERIFY(wav(source, rate, std::vector<float>(2400 * 2, .2f)));
        auto device = std::make_unique<CallbackTestOutput>();
        auto *output = device.get();
        FFmpegPlaybackBackend backend(std::move(device), audio::OutputDeviceConfig{{}, {}, rate, true});
        const auto prepared = loadImpulseFile({ir, true, false}, rate, {});
        QVERIFY(prepared);
        backend.setVolume(1);
        backend.setConvolution({prepared.value(), true, 1});
        backend.setSource(QUrl::fromLocalFile(source));
        backend.finishAfterCurrent();
        backend.play();
        QSignalSpy ended(&backend, &IPlaybackBackend::ended);
        QTRY_COMPARE(output->generation(), 1);
        bool heardTail = false;
        std::array<float, 480 * 2> buffer{};
        for (int i = 0; i < 20 && ended.isEmpty(); ++i) {
            if (!output->pull(buffer))
                break; // The worker can close output just before delivering ended.
            if (i >= 10 && buffer.back() > .09)
                heardTail = true;
            QTest::qWait(3);
            QVERIFY(backend.position() <= 50);
        }
        QTRY_COMPARE(ended.count(), 1);
        QCOMPARE(backend.position(), 50);
        QVERIFY(heardTail);
    }

    void settingsPersistenceFailureAndLegacyBackendField() {
        QTemporaryDir dir;
        StoreFixture store(dir.filePath("settings.db"));
        QueueService queue(store.queueRepo, store.songRepo, store.db);
        TransitionAudio audio;
        PlayerEngine player(audio, queue);
        bool save = false;
        AudioSettingsService service(audio, player, {}, [&](const AudioSettings &) { return save; });
        auto settings = service.settings();
        settings.crossfadeSeconds = 4;
        QVERIFY(!service.update(settings));
        QCOMPARE(service.settings().crossfadeSeconds, 0.0);
        save = true;
        QVERIFY(service.update(settings));
        QCOMPARE(service.settings().crossfadeSeconds, 4.0);
        QCOMPARE(service.activeBackend(), QString("ffmpeg"));

        const auto legacy = parseAudioSettings({{"backend", "qt"}, {"crossfade_seconds", 2.5}});
        QVERIFY(legacy);
        QCOMPARE(legacy.value().crossfadeSeconds, 2.5);
    }
};
QTEST_GUILESS_MAIN(AudioPipelineTest)
#include "audio_pipeline_test.moc"
