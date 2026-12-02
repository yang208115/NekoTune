#include "domain/playback/extension_dsp_settings.h"
#include "infrastructure/playback/ffmpeg_playback_backend.h"
#include "infrastructure/playback/pcm_decoder.h"
#include "infrastructure/playback/pcm_dsp.h"
#include "infrastructure/playback/pcm_renderer.h"
#include "infrastructure/playback/pcm_capture_buffer.h"
#include "audio_engine/pull_audio_stream.h"
#include "audio_engine/convolution.h"
#include "infrastructure/playback/pcm_output_clock.h"
#include <QPointer>
#include <algorithm>
#include <optional>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/semaphore.h>
#else
#include <cerrno>
#include <semaphore.h>
#endif

namespace nekotune {
namespace {
// Waking must not use a C++ library's mutex-based atomic wait fallback.
// One pending wake is enough because the producer drains the available work.
class CallbackWake final {
  public:
    CallbackWake() {
#if defined(_WIN32)
        m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_event)
            throw std::system_error(int(GetLastError()), std::system_category(), "Create audio wake event");
#elif defined(__APPLE__)
        const auto status = semaphore_create(mach_task_self(), &m_semaphore, SYNC_POLICY_FIFO, 0);
        if (status != KERN_SUCCESS)
            throw std::system_error(status, std::system_category(), "Create audio wake semaphore");
#else
        if (sem_init(&m_semaphore, 0, 0) != 0)
            throw std::system_error(errno, std::generic_category(), "Create audio wake semaphore");
#endif
    }
    ~CallbackWake() {
#if defined(_WIN32)
        CloseHandle(m_event);
#elif defined(__APPLE__)
        semaphore_destroy(mach_task_self(), m_semaphore);
#else
        sem_destroy(&m_semaphore);
#endif
    }
    void signal() noexcept {
        if (m_pending.exchange(true, std::memory_order_release))
            return;
#if defined(_WIN32)
        SetEvent(m_event);
#elif defined(__APPLE__)
        semaphore_signal(m_semaphore);
#else
        sem_post(&m_semaphore);
#endif
    }
    void wait() noexcept {
#if defined(_WIN32)
        WaitForSingleObject(m_event, INFINITE);
#elif defined(__APPLE__)
        while (semaphore_wait(m_semaphore) == KERN_ABORTED) {}
#else
        while (sem_wait(&m_semaphore) != 0 && errno == EINTR) {}
#endif
        m_pending.exchange(false, std::memory_order_acquire);
    }

  private:
    static_assert(std::atomic<bool>::is_always_lock_free);
    std::atomic<bool> m_pending{false};
#if defined(_WIN32)
    HANDLE m_event{};
#elif defined(__APPLE__)
    semaphore_t m_semaphore{};
#else
    sem_t m_semaphore{};
#endif
};

// Only this state is reachable from the native device callbacks. The bridge
// thread translates producer notifications into Qt events.
struct OutputCallbackState {
    audio::PullAudioStream stream;
    CallbackWake wake;
    std::atomic<bool> lost{false};

    audio::OutputCallbacks callbacks() noexcept {
        return {this,
                [](void *context, std::span<float> output) noexcept {
                    auto &state = *static_cast<OutputCallbackState *>(context);
                    if (state.stream.pull(output))
                        state.wake.signal();
                },
                [](void *context) noexcept {
                    auto &state = *static_cast<OutputCallbackState *>(context);
                    state.lost.store(true, std::memory_order_release);
                    state.wake.signal();
                }};
    }
};

std::optional<audio::OutputDeviceConfig> outputConfig(const QAudioDevice &device) {
    if (device.isNull())
        return std::nullopt;
    return audio::OutputDeviceConfig{device.id().toStdString(), device.description().toStdString(),
                                     device.preferredFormat().sampleRate(), device.isDefault()};
}
} // namespace

class PcmOutputWorker final : public QObject {
  public:
    PcmOutputWorker(FFmpegPlaybackBackend *backend, std::unique_ptr<audio::IAudioOutputDevice> device,
                    std::optional<audio::OutputDeviceConfig> selection)
        : owner(backend), selection(std::move(selection)), output(std::move(device)) {
        if (this->selection)
            rate = this->selection->sampleRate;
        bridge = std::thread([this] {
            while (!stopBridge.load(std::memory_order_acquire)) {
                callback.wake.wait();
                if (!pumpQueued.exchange(true, std::memory_order_acq_rel)) {
                    QMetaObject::invokeMethod(this, [this] {
                        pumpQueued.store(false, std::memory_order_release);
                        tick();
                    }, Qt::QueuedConnection);
                }
            }
        });
    }
    ~PcmOutputWorker() override {
        clear({});
        stopBridge.store(true, std::memory_order_release);
        callback.wake.signal();
        bridge.join();
    }
    template <class F> void post(F callback, bool checkGeneration = true) {
        const auto generation = epoch;
        QPointer<FFmpegPlaybackBackend> guard = owner;
        QMetaObject::invokeMethod(
            owner,
            [guard, generation, checkGeneration, callback = std::move(callback)] {
                if (guard && (!checkGeneration || guard->m_generation == generation))
                    callback(*guard);
            },
            Qt::QueuedConnection);
    }
    void clear(const QUrl &keep) {
        closeOutput();
        if (loaded)
            loaded->cancel();
        if (nextDecoder)
            nextDecoder->cancel();
        renderer.reset();
        loaded.reset();
        nextDecoder.reset();
        for (const auto &url : sources)
            if (url != keep)
                post([url](auto &backend) { emit backend.sourceReleased(url); }, false);
        sources.clear();
        if (!keep.isEmpty())
            sources.push_back(keep);
        owner->m_capture->reset(epoch);
        clock.reset();
        lastPositionNotification = -1;
        consumed = 0;
        publicStart = 0;
        reportedReady = false;
        reportedNext = false;
        reportedNextFailure = false;
        started = false;
        waitingForReadyAck = false;
        audibleInfo = {};
        outgoingInfo.reset();
        mixing = false;
        failed = false;
        deferred.reset();
        nextRequest = {};
        authorizedToken = 0;
        finishRequested = false;
    }
    void reset(const QUrl &url, qint64 seekMs, quint64 generation, bool resume, bool confirmSeek = false) {
        epoch = generation;
        clear(url);
        publicSource = url;
        publicBaseMs = seekMs;
        playing = resume;
        seeking = confirmSeek;
        if (url.isEmpty())
            return;
        loaded = makeDecoder(url, seekMs);
        if (rate > 0)
            createRenderer();
    }
    std::shared_ptr<IAudioDecoder> makeDecoder(const QUrl &url, qint64 seekMs = 0) {
        return std::make_shared<PcmDecoder>(url, seekMs, 0, [this] { callback.wake.signal(); });
    }
    void createRenderer() {
        renderer = std::make_unique<PcmRenderer>(rate, loaded);
        renderer->setReplayGain(replayGain);
        if (nextDecoder) {
            renderer->preload(nextDecoder, nextRequest);
            if (authorizedToken)
                renderer->authorize(authorizedToken);
        }
        if (finishRequested)
            renderer->finishAfterCurrent();
    }
    qint64 position() const {
        if (rate <= 0)
            return publicBaseMs;
        auto mediaFrame = clock.mediaFrame(consumed);
        if (renderer && renderer->finished())
            mediaFrame = std::min(mediaFrame, renderer->framesRendered());
        return publicBaseMs + std::max<qint64>(0, mediaFrame - publicStart) * 1000 / rate;
    }
    audio::RackSettings rackSettings() const {
        auto settings = playbackRackSettings(equalizer, effectsRack);
        settings.limiterEnabled = false;
        if (extensionDsp.order)
            settings.order = *extensionDsp.order;
        for (std::size_t i = 0; i < extensionDsp.bindings.size(); ++i) {
            const auto &binding = extensionDsp.bindings[i];
            if (binding.enabled && binding.lane && binding.lane->available())
                settings.enabledEffects |= 1u << (i + 1);
        }
        settings.convolution = convolution;
        if (rate > 0 && convolution.impulse && audio::impulseFormat(*convolution.impulse).sampleRate != rate)
            settings.convolution.enabled = false;
        return settings;
    }
    void reportRate(int sampleRate) {
        post([sampleRate](auto &backend) {
            if (backend.m_sampleRate != sampleRate) {
                backend.m_sampleRate = sampleRate;
                emit backend.backendChanged();
            }
        }, false);
    }
    void reportPath() {
        AudioSignalPath path;
        path.supported = true;
        path.rackRevision = rackRevision;
        path.replayGainMode = replayGain.mode;
        path.volume = volume;
        path.mixing = mixing;
        const auto appendRoute = [&](const DecodedAudioInfo &info, const QString &role) {
            path.routes.append({role, {info.codec, info.sampleRate, info.channels, info.bitDepth, info.stereoLayout},
                                resolveReplayGain(replayGain, info.replayGain)});
        };
        if (outgoingInfo)
            appendRoute(*outgoingInfo, QStringLiteral("outgoing"));
        if (audibleInfo.ready)
            appendRoute(audibleInfo, mixing ? QStringLiteral("incoming") : QStringLiteral("current"));
        for (std::size_t i = 0; i < extensionDsp.bindings.size(); ++i) {
            const auto &binding = extensionDsp.bindings[i];
            if (binding.lane)
                path.extensionDsp.insert(unsigned(i + 1), {binding.id, binding.name, dspFaultKey(binding.lane->fault())});
        }
        if (outputOpen) {
            path.rack = producerRack.configuredRack();
            path.rack.limiterActive = true;
            path.limiterLookaheadFrames = int(callback.stream.dspLatency());
            path.device = QString::fromStdString(outputFormat.deviceName.empty() ? selection->name : outputFormat.deviceName);
            path.driver = QString::fromStdString(outputFormat.driver);
            path.outputMode = outputFormat.exclusive ? QStringLiteral("exclusive") : QStringLiteral("shared");
            path.outputSampleRate = outputFormat.deviceSampleRate;
            path.callbackSampleRate = outputFormat.sampleRate;
            path.stereoOutput = outputFormat.stereoDevice;
            path.resamplerBypassed = audio::canBypassResampler(
                audibleInfo.sampleRate, path.outputSampleRate,
                audibleInfo.stereoLayout && path.stereoOutput && rate == path.outputSampleRate, mixing);
        } else {
            const auto settings = rackSettings();
            path.rack.route = settings.activeRoute().value_or(0);
            for (std::size_t i = 0; i < extensionDsp.bindings.size(); ++i)
                if (extensionDsp.bindings[i].clippingRisk)
                    path.rack.clippingRiskMask |= settings.enabledEffects & (1u << (i + 1));
            if (settings.convolution.enabled && settings.convolution.impulse) {
                path.rack.convolutionTaps = audio::impulseFormat(*settings.convolution.impulse).taps;
                if (settings.convolution.mix > 0 && audio::impulseClippingRisk(*settings.convolution.impulse))
                    path.rack.clippingRiskMask |= audio::effectBit(audio::RackEffect::Convolution);
            }
        }
        if (reportedPathEpoch == epoch && reportedPath == path)
            return;
        reportedPath = path;
        reportedPathEpoch = epoch;
        post([path = std::move(path)](auto &backend) {
            if (backend.m_signalPath == path)
                return;
            const bool bypassChanged = backend.m_signalPath.resamplerBypassed != path.resamplerBypassed;
            backend.m_signalPath = path;
            if (bypassChanged)
                emit backend.resamplerBypassChanged();
            emit backend.signalPathChanged();
        });
    }
    void selectDevice(const QAudioDevice &value, quint64 revision) {
        deviceRevision = revision;
        if (device == value && !failed)
            return;
        if (outputOpen)
            pollClock();
        const qint64 mediaPosition = position();
        const auto url = publicSource;
        const bool resume = playing;
        device = value;
        selection = outputConfig(device);
        rate = selection ? selection->sampleRate : 0;
        reportRate(rate);
        reset(url, mediaPosition, epoch, resume, seeking);
    }
    void preload(const PreloadRequest &request) {
        if (!renderer || !renderer->canPreload() || clock.transitionPending()) {
            if (deferred && deferred->source != request.source) {
                const auto url = deferred->source;
                sources.erase(std::remove(sources.begin(), sources.end(), url), sources.end());
                post([url](auto &backend) { emit backend.sourceReleased(url); }, false);
            }
            if (std::find(sources.begin(), sources.end(), request.source) == sources.end())
                sources.push_back(request.source);
            deferred = request;
            return;
        }
        nextDecoder = makeDecoder(request.source);
        nextRequest = request;
        authorizedToken = 0;
        finishRequested = false;
        reportedNext = false;
        reportedNextFailure = false;
        if (std::find(sources.begin(), sources.end(), request.source) == sources.end())
            sources.push_back(request.source);
        renderer->preload(nextDecoder, request);
    }
    void cancelNext() {
        if (deferred) {
            const auto url = deferred->source;
            deferred.reset();
            sources.erase(std::remove(sources.begin(), sources.end(), url), sources.end());
            post([url](auto &backend) { emit backend.sourceReleased(url); }, false);
        }
        if (!renderer || !nextDecoder)
            return;
        const bool scheduled = renderer->hasScheduledTransition() || clock.transitionPending();
        if (scheduled) {
            reset(publicSource, position(), epoch, playing);
            return;
        }
        if (nextDecoder) {
            const auto url = nextDecoder->source;
            nextDecoder->cancel();
            renderer->cancelNext();
            nextDecoder.reset();
            sources.erase(std::remove(sources.begin(), sources.end(), url), sources.end());
            post([url](auto &backend) { emit backend.sourceReleased(url); }, false);
        }
        nextRequest = {};
        authorizedToken = 0;
        reportedNext = false;
    }
    void authorize(quint64 token) {
        if (nextDecoder && token == nextRequest.token) {
            authorizedToken = token;
            renderer->authorize(token);
        }
    }
    void finishAfterCurrent() {
        finishRequested = true;
        if (renderer)
            renderer->finishAfterCurrent();
    }
    void setPlaying(bool value) {
        playing = value;
        callback.stream.setPlaying(playing);
        if (!playing)
            producerReduction.store(0, std::memory_order_relaxed);
        if (!value) {
            pollClock();
            post([](auto &backend) { emit backend.stateChanged(PlayerState::Paused); });
        } else if (started) {
            post([](auto &backend) { emit backend.stateChanged(PlayerState::Playing); });
        }
    }
    void pollClock() {
        if (!outputOpen || rate <= 0)
            return;
        const bool drained = callback.stream.drained();
        consumed = qint64(callback.stream.audibleFrames());
        audio::PullAudioStream::CaptureBlock block;
        while (callback.stream.takeCapture(block))
            owner->m_capture->append(std::span(block.samples).first(block.frames * 2), qint64(block.firstFrame));
        if (clock.mediaFrame(consumed) > 0 && !started && playing) {
            started = true;
            post([](auto &backend) { emit backend.stateChanged(PlayerState::Playing); });
        }
        owner->m_capture->advance(consumed, rate, 1, position());
        const auto events = clock.advance(consumed, drained);
        for (const auto &event : events) {
            if (event.token) {
                const auto outgoingPosition = publicBaseMs + std::max<qint64>(0, event.frame - publicStart) * 1000 / rate;
                post([outgoingPosition](auto &backend) {
                    backend.m_position = outgoingPosition;
                    emit backend.positionChanged(outgoingPosition);
                });
                if (event.mixing) {
                    outgoingInfo = audibleInfo;
                    outgoingSource = publicSource;
                }
                audibleInfo = event.info;
                mixing = event.mixing;
                publicSource = event.source;
                publicBaseMs = 0;
                publicStart = event.frame;
                loaded = nextDecoder;
                if (loaded) audibleInfo.replayGain = loaded->info().replayGain;
                nextDecoder.reset();
                nextRequest = {};
                authorizedToken = 0;
                reportedNext = false;
                post([event, gain = audibleInfo.replayGain](auto &backend) {
                    backend.m_source = event.source;
                    backend.m_metadata = event.info.metadata;
                    backend.m_replayGainData = gain;
                    backend.m_duration = event.info.durationMs;
                    backend.m_seekable = event.info.seekable;
                    backend.m_position = 0;
                    emit backend.nextTrackStarted(event.token);
                    emit backend.durationChanged(backend.m_duration);
                    emit backend.metadataChanged();
                    emit backend.replayGainChanged();
                    emit backend.seekableChanged();
                });
            }
            if (!event.releasedSource.isEmpty()) {
                mixing = false;
                outgoingInfo.reset();
                const auto url = event.releasedSource;
                sources.erase(std::remove(sources.begin(), sources.end(), url), sources.end());
                post([url](auto &backend) { emit backend.sourceReleased(url); }, false);
            }
            if (event.ended) {
                playing = false;
                closeOutput();
                post([value = position()](auto &backend) {
                    backend.m_position = value;
                    emit backend.positionChanged(value);
                    emit backend.ended();
                });
            }
        }
        if (!events.empty())
            reportPath();
        if (seeking && loaded && (clock.mediaFrame(consumed) > 0 || !playing) && reportedReady &&
            (loaded->info().decodedFrames > 0 || loaded->info().eof)) {
            seeking = false;
            post([value = position()](auto &backend) {
                backend.m_position = value;
                emit backend.seeked(value);
            });
        }
        const auto value = position();
        if (value != lastPositionNotification &&
            (lastPositionNotification < 0 || !playing || std::abs(value - lastPositionNotification) >= 20)) {
            lastPositionNotification = value;
            post([value](auto &backend) {
                if (backend.m_position != value) {
                    backend.m_position = value;
                    emit backend.positionChanged(value);
                }
            });
        }
    }
    bool openOutput() {
        if (!output)
            return false;
        outputFormat = output->open(*selection, callback.callbacks());
        if (outputFormat.sampleRate <= 0)
            return false;
        outputOpen = true;
        if (!renderer || rate != outputFormat.sampleRate) {
            rate = outputFormat.sampleRate;
            createRenderer();
        }
        reportRate(rate);
        // Hardware buffering is counted separately by the callback clock.
        const auto fadeIn = streamGeneration || seeking || publicBaseMs > 0 ? rate / 200 : 0;
        producerRack.prepare(rate, audio::PullAudioStream::BlockFrames, 2);
        rackTail = 0;
        rackFinishing = false;
        audio::RackSettings rear;
        rear.limiterEnabled = true;
        if (!producerRack.publish(rackSettings()) ||
            !callback.stream.prepare(rate, size_t(rate) * 60 / 1000, outputFormat.latencyFrames, ++streamGeneration,
                                     rear, fadeIn, true)) {
            closeOutput();
            return false;
        }
        callback.stream.setCapture(owner->m_capture->isEnabled());
        callback.stream.setVolume(float(volume));
        callback.stream.setPlaying(playing);
        clock.reset(qint64(callback.stream.dspLatency()));
        reportPath();
        return true;
    }
    void publishRack() {
        if (outputOpen && !producerRack.publish(rackSettings()))
            outputError("Invalid DSP settings");
    }
    void setExtensionDsp(const ExtensionDspProgram &program) {
        if (!std::equal(extensionDsp.bindings.begin(), extensionDsp.bindings.end(), program.bindings.begin(),
                        [](const auto &previous, const auto &next) { return previous.lane == next.lane; }))
            ++rackRevision;
        extensionDsp = program;
        for (std::size_t i = 0; i < dspSlots.size(); ++i) {
            const auto &binding = program.bindings[i];
            dspSlots[i].bind(binding.enabled ? binding.lane : nullptr, binding.parameters, binding.clippingRisk);
        }
        publishRack();
        reportPath();
    }
    void closeOutput() {
        producerReduction.store(0, std::memory_order_relaxed);
        callback.stream.setPlaying(false);
        if (outputOpen) {
            output->close();
            outputOpen = outputStarted = false;
        }
        callback.lost.store(false, std::memory_order_relaxed);
    }
    void outputError(const QString &message) {
        playing = false;
        failed = true;
        closeOutput();
        reportPath();
        post([message, revision = deviceRevision](auto &backend) {
            if (backend.m_deviceRevision != revision)
                return;
            backend.suspendAudioOutput();
            emit backend.audioOutputError(message);
        });
    }
    void tick() {
        if (!loaded || failed)
            return;
        if (callback.lost.exchange(false, std::memory_order_acq_rel)) {
            pollClock();
            outputError("Audio output failed");
            return;
        }
        // Audible boundaries precede decoder errors discovered in the same pump.
        // In particular, an incoming stream that fails after it has started is
        // a current-track failure rather than a speculative preload failure.
        if (outputOpen) pollClock();
        const auto info = loaded->info();
        if (!info.error.isEmpty()) {
            failed = true;
            playing = false;
            closeOutput();
            reportPath();
            post([info, eligible = clock.mediaFrame(consumed) == 0 && info.fallbackEligible](auto &backend) {
                emit backend.decoderFailure(info.error, eligible);
            });
            return;
        }
        if (info.ready && !reportedReady) {
            reportedReady = true;
            waitingForReadyAck = true;
            audibleInfo = info;
            reportPath();
            post([info, decoder = std::weak_ptr(loaded)](auto &backend) {
                backend.m_metadata = info.metadata;
                backend.m_replayGainData = info.replayGain;
                backend.m_duration = info.durationMs;
                backend.m_seekable = info.seekable;
                emit backend.metadataChanged();
                emit backend.replayGainChanged();
                emit backend.durationChanged(info.durationMs);
                emit backend.seekableChanged();
                backend.dispatch([decoder](auto &worker) {
                    if (worker.loaded == decoder.lock())
                        worker.waitingForReadyAck = false;
                });
            });
        }
        // The owner can enqueue a preload or final-track decision from the metadata signals.
        if (waitingForReadyAck)
            return;
        if (nextDecoder) {
            const auto nextInfo = nextDecoder->info();
            if ((!nextInfo.error.isEmpty() && !reportedNextFailure) ||
                (!reportedNext && nextInfo.eof && !nextDecoder->available())) {
                reportedNext = true;
                reportedNextFailure = true;
                post([token = nextRequest.token, message = nextInfo.error.isEmpty() ? QString("Empty audio source")
                                                                                    : nextInfo.error](auto &backend) {
                    emit backend.nextFailed(token, message);
                });
            } else if (!reportedNext && nextInfo.ready &&
                       nextDecoder->available() >= size_t(std::min(nextInfo.sampleRate / 4, 4096))) {
                reportedNext = true;
                post([token = nextRequest.token](auto &backend) { emit backend.nextReady(token); });
            } else if (!reportedNext && nextInfo.ready && nextInfo.eof && nextDecoder->available()) {
                reportedNext = true;
                post([token = nextRequest.token](auto &backend) { emit backend.nextReady(token); });
            }
        }
        if (!playing || !selection || !info.ready) {
            if (seeking && reportedReady && !playing && (info.decodedFrames > 0 || info.eof)) {
                seeking = false;
                post([value = publicBaseMs](auto &backend) {
                    backend.m_position = value;
                    emit backend.seeked(value);
                });
            }
            return;
        }
        if (!outputOpen && !openOutput()) {
            outputError("Unable to open audio output");
            return;
        }
        auto &stream = callback.stream;
        size_t budget = 8192;
        while (budget && !stream.inputEnded()) {
            const auto frames = std::min({budget, stream.writableFrames(), audio::PullAudioStream::BlockFrames});
            if (!frames)
                break;
            // Keep decoder/resampler history until the next-track decision is
            // due. The lead includes the audio already handed to the device.
            if (renderer->waitingForPlan() && info.eof && !clock.transitionPending() &&
                renderer->framesRendered() - clock.mediaFrame(consumed) + renderer->bufferedFrames() <= rate / 100)
                renderer->releasePlanWait();
            budget -= frames;
            auto pcm = rackFinishing ? std::vector<float>(2 * std::min(rackTail, frames)) : renderer->render(frames);
            clock.append(renderer->takeBoundaries());
            if (!pcm.empty()) {
                audio::DspObservation observation;
                observation.rackRevision = rackRevision;
                const auto subscription = stream.telemetrySubscription();
                const bool observed = subscription & 1;
                producerRack.processBlock(pcm, 0, pcm.size() / 2, observed ? &observation : nullptr);
                producerReduction.store(producerRack.gainReductionDb(), std::memory_order_relaxed);
                if (stream.write(pcm, streamGeneration, observed ? &observation : nullptr, subscription) != pcm.size() / 2) {
                    outputError("Unable to queue output PCM");
                    return;
                }
            }
            if (rackFinishing) {
                rackTail -= pcm.size() / 2;
            } else if (renderer->finished()) {
                rackFinishing = true;
                rackTail = producerRack.convolutionTailFrames();
            }
            if (rackFinishing && !rackTail) {
                stream.finishInput(streamGeneration);
                break;
            }
            if (pcm.empty() && !rackFinishing)
                break;
        }
        if (!outputStarted && (stream.queuedFrames() || stream.inputEnded())) {
            if (!output->start()) {
                outputError("Unable to start audio output");
                return;
            }
            outputStarted = true;
        }
        if (!budget && stream.writableFrames() && !stream.inputEnded())
            callback.wake.signal();
        if (deferred && renderer->canPreload() && !nextDecoder) {
            auto request = *deferred;
            deferred.reset();
            preload(request);
        }
        pollClock();
    }
    QPointer<FFmpegPlaybackBackend> owner;
    quint64 epoch = 0;
    QAudioDevice device;
    std::optional<audio::OutputDeviceConfig> selection;
    std::unique_ptr<audio::IAudioOutputDevice> output;
    audio::OutputDeviceFormat outputFormat;
    OutputCallbackState callback;
    std::atomic<bool> stopBridge{false}, pumpQueued{false};
    std::thread bridge;
    quint64 streamGeneration = 0, deviceRevision = 0, authorizedToken = 0;
    int rate = 0;
    double volume = .8;
    bool playing = false, seeking = false, reportedReady = false, reportedNext = false, reportedNextFailure = false,
         started = false, failed = false, waitingForReadyAck = false, outputOpen = false, outputStarted = false,
         mixing = false, finishRequested = false;
    QUrl publicSource, outgoingSource;
    qint64 publicBaseMs = 0, publicStart = 0, consumed = 0, lastPositionNotification = -1;
    DecodedAudioInfo audibleInfo;
    std::optional<DecodedAudioInfo> outgoingInfo;
    AudioSignalPath reportedPath;
    quint64 reportedPathEpoch = 0;
    EqualizerSettings equalizer;
    audio::EffectsRackSettings effectsRack;
    audio::RackConvolution convolution;
    ExtensionDspProgram extensionDsp;
    std::array<audio::ExtensionDspSlot, audio::MaxExtensionDspNodes> dspSlots;
    std::array<audio::IDspModule *, audio::MaxExtensionDspNodes> dspModules{
        &dspSlots[0], &dspSlots[1], &dspSlots[2], &dspSlots[3], &dspSlots[4], &dspSlots[5], &dspSlots[6]};
    audio::DspChain producerRack{dspModules};
    std::atomic<float> producerReduction{0};
    std::size_t rackTail = 0;
    std::uint64_t rackRevision = 1;
    bool rackFinishing = false;
    ReplayGainSettings replayGain;
    std::shared_ptr<IAudioDecoder> loaded, nextDecoder;
    std::unique_ptr<PcmRenderer> renderer;
    PreloadRequest nextRequest;
    std::optional<PreloadRequest> deferred;
    std::vector<QUrl> sources;
    PcmOutputClock clock;
};
FFmpegPlaybackBackend::FFmpegPlaybackBackend()
    : FFmpegPlaybackBackend(audio::makeNativeAudioOutputDevice(), std::nullopt) {}

FFmpegPlaybackBackend::FFmpegPlaybackBackend(std::unique_ptr<audio::IAudioOutputDevice> output,
                                             std::optional<audio::OutputDeviceConfig> selection)
    : m_capture(std::make_shared<PcmCaptureBuffer>()), m_injectedOutputAvailable(selection.has_value()) {
    m_signalPath.supported = true;
    m_worker = new PcmOutputWorker(this, std::move(output), std::move(selection));
    m_worker->moveToThread(&m_thread);
    m_thread.setObjectName("PCM audio output");
    m_thread.start();
    if (m_injectedOutputAvailable)
        return;
    m_outputs = std::make_unique<AudioOutputDevices>();
    m_outputs->setParent(this);
    connect(m_outputs.get(), &AudioOutputDevices::changed, this, &IPlaybackBackend::audioOutputsChanged);
    connect(m_outputs.get(), &AudioOutputDevices::deviceChanged, this, [this] {
        const auto device = m_outputs->device();
        const auto revision = ++m_deviceRevision;
        dispatch([device, revision](auto &worker) { worker.selectDevice(device, revision); });
    });
    connect(m_outputs.get(), &AudioOutputDevices::availabilityChanged, this, [this](bool available) {
        emit audioOutputAvailabilityChanged(available);
        if (!available)
            pause();
    });
}
FFmpegPlaybackBackend::~FFmpegPlaybackBackend() {
    ++m_generation;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { delete worker; }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}
void FFmpegPlaybackBackend::dispatch(std::function<void(PcmOutputWorker &)> operation) {
    QMetaObject::invokeMethod(
        m_worker, [worker = m_worker, operation = std::move(operation)] {
            operation(*worker);
            worker->reportPath();
            worker->tick();
        }, Qt::QueuedConnection);
}
void FFmpegPlaybackBackend::setPcmCaptureEnabled(bool enabled) {
    m_capture->setEnabled(enabled);
    dispatch([enabled](auto &worker) { worker.callback.stream.setCapture(enabled); });
}
QVector<sdk::PcmBlock> FFmpegPlaybackBackend::takePcmBlocks() { return m_capture->take(m_generation); }
void FFmpegPlaybackBackend::setSource(const QUrl &url) {
    m_source = url;
    m_position = 0;
    m_duration = 0;
    m_metadata = {};
    m_replayGainData = {};
    m_seekable = false;
    const auto generation = ++m_generation;
    dispatch([url, generation](auto &worker) { worker.reset(url, 0, generation, false); });
    emit seekableChanged();
    emit replayGainChanged();
}
void FFmpegPlaybackBackend::play() {
    if (!audioOutputAvailable()) {
        suspendAudioOutput();
        return;
    }
    emit stateChanged(PlayerState::Loading);
    const auto url = m_source;
    const auto generation = m_generation;
    dispatch([url, generation](auto &worker) {
        if (!worker.loaded && !url.isEmpty())
            worker.reset(url, 0, generation, true);
        else
            worker.setPlaying(true);
    });
}
void FFmpegPlaybackBackend::pause() {
    dispatch([](auto &worker) { worker.setPlaying(false); });
}
void FFmpegPlaybackBackend::stop() {
    m_position = 0;
    const auto generation = ++m_generation;
    const auto url = m_source;
    dispatch([url, generation](auto &worker) {
        worker.epoch = generation;
        worker.clear(url);
        worker.publicSource = url;
        worker.publicBaseMs = 0;
        worker.playing = false;
    });
    emit positionChanged(0);
    emit stateChanged(PlayerState::Stopped);
}
void FFmpegPlaybackBackend::seek(qint64 position) {
    if (!m_seekable)
        return;
    const auto generation = ++m_generation;
    const auto url = m_source;
    const auto target = std::clamp<qint64>(position, 0, std::max<qint64>(0, m_duration));
    dispatch([url, generation, target](auto &worker) { worker.reset(url, target, generation, worker.playing, true); });
}
void FFmpegPlaybackBackend::setVolume(double volume) {
    m_volume = volume;
    dispatch([volume](auto &worker) {
        worker.volume = std::clamp(volume, 0.0, 1.0);
        worker.callback.stream.setVolume(float(worker.volume));
    });
}
void FFmpegPlaybackBackend::setAudioOutput(const QString &id, const QString &port) {
    if (m_outputs)
        m_outputs->select(id, port);
}
void FFmpegPlaybackBackend::setAudioOutputPort(const QString &id, const QString &port, OutputCompletion done) {
    if (m_outputs)
        m_outputs->selectPort(id, port, std::move(done));
    else
        IPlaybackBackend::setAudioOutputPort(id, port, std::move(done));
}
void FFmpegPlaybackBackend::suspendAudioOutput() {
    if (m_injectedOutputAvailable) {
        m_injectedOutputAvailable = false;
        emit audioOutputAvailabilityChanged(false);
    }
    if (m_outputs)
        m_outputs->suspend();
    pause();
}
void FFmpegPlaybackBackend::shutdown() {
    ++m_generation;
    m_source = QUrl{};
    QMetaObject::invokeMethod(
        m_worker,
        [worker = m_worker] {
            worker->playing = false;
            worker->clear({});
            worker->publicSource = QUrl{};
        },
        Qt::BlockingQueuedConnection);
}
void FFmpegPlaybackBackend::preloadNext(const PreloadRequest &request) {
    dispatch([request](auto &worker) { worker.preload(request); });
}
void FFmpegPlaybackBackend::cancelPreload() {
    dispatch([](auto &worker) { worker.cancelNext(); });
}
void FFmpegPlaybackBackend::authorizeTransition(quint64 token) {
    dispatch([token](auto &worker) { worker.authorize(token); });
}
void FFmpegPlaybackBackend::finishAfterCurrent() {
    dispatch([](auto &worker) { worker.finishAfterCurrent(); });
}
void FFmpegPlaybackBackend::setEqualizer(const EqualizerSettings &settings) {
    dispatch([settings](auto &worker) {
        worker.equalizer = settings;
        worker.publishRack();
    });
}
void FFmpegPlaybackBackend::setEffectsRack(const audio::EffectsRackSettings &settings) {
    dispatch([settings](auto &worker) {
        worker.effectsRack = settings;
        worker.publishRack();
    });
}
void FFmpegPlaybackBackend::setExtensionDspProgram(const ExtensionDspProgram &program) {
    dispatch([program](auto &worker) { worker.setExtensionDsp(program); });
}
void FFmpegPlaybackBackend::setConvolution(const audio::RackConvolution &convolution) {
    dispatch([convolution](auto &worker) {
        worker.convolution = convolution;
        worker.publishRack();
    });
}
float FFmpegPlaybackBackend::gainReductionDb() const {
    return m_worker->producerReduction.load(std::memory_order_relaxed);
}
void FFmpegPlaybackBackend::setSignalTelemetryEnabled(bool enabled) {
    m_worker->callback.stream.setTelemetryEnabled(enabled);
}
std::optional<audio::SignalTelemetry> FFmpegPlaybackBackend::takeSignalTelemetry() {
    return m_worker->callback.stream.takeTelemetry();
}
void FFmpegPlaybackBackend::setReplayGain(const ReplayGainSettings &settings) {
    dispatch([settings](auto &worker) {
        worker.replayGain = settings;
        if (worker.renderer) worker.renderer->setReplayGain(settings);
    });
}
void FFmpegPlaybackBackend::updateReplayGainData(const QUrl &source, const ReplayGainData &data) {
    if (source == m_source) {
        m_replayGainData = replaceReplayGainAnalysis(m_replayGainData, data);
        emit replayGainChanged();
    }
    dispatch([source, data](auto &worker) {
        if (worker.renderer) worker.renderer->updateReplayGainData(source, data);
        if (worker.publicSource == source)
            worker.audibleInfo.replayGain = replaceReplayGainAnalysis(worker.audibleInfo.replayGain, data);
        if (worker.outgoingInfo && worker.outgoingSource == source)
            worker.outgoingInfo->replayGain = replaceReplayGainAnalysis(worker.outgoingInfo->replayGain, data);
    });
}
} // namespace nekotune
