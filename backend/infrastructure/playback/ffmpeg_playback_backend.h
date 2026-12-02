#pragma once
#include "audio_engine/audio_output_device.h"
#include "domain/playback/playback_backend.h"
#include "infrastructure/playback/audio_output_devices.h"
#include <QThread>
#include <memory>
#include <optional>
namespace nekotune {
class PcmOutputWorker;
class PcmCaptureBuffer;
class FFmpegPlaybackBackend final : public IPlaybackBackend {
    Q_OBJECT
  public:
    FFmpegPlaybackBackend();
    // An explicit selection also allows a virtual device independent of host inventory.
    FFmpegPlaybackBackend(std::unique_ptr<audio::IAudioOutputDevice> output,
                          std::optional<audio::OutputDeviceConfig> selection);
    ~FFmpegPlaybackBackend() override;
    QString backendName() const override { return QStringLiteral("ffmpeg"); }
    BackendCapabilities backendCapabilities() const override { return {true, true, true, true, true}; }
    bool supportsPcmCapture() const override { return true; }
    void setPcmCaptureEnabled(bool enabled) override;
    QVector<sdk::PcmBlock> takePcmBlocks() override;
    void setSource(const QUrl &url) override;
    QUrl source() const override { return m_source; }
    void play() override;
    void pause() override;
    void stop() override;
    void seek(qint64 position) override;
    bool seekable() const override { return m_seekable; }
    void setVolume(double volume) override;
    double volume() const override { return m_volume; }
    void setPlaybackRate(double) override {}
    double playbackRate() const override { return 1; }
    bool supportsPlaybackRate() const override { return false; }
    qint64 position() const override { return m_position; }
    qint64 duration() const override { return m_duration; }
    AudioMetadata metadata() const override { return m_metadata; }
    QList<AudioOutputDevice> audioOutputs() const override { return m_outputs ? m_outputs->outputs() : QList<AudioOutputDevice>{}; }
    QString activeAudioOutputId() const override { return m_outputs ? m_outputs->activeId() : QString{}; }
    bool audioOutputAvailable() const override { return m_outputs ? m_outputs->available() : m_injectedOutputAvailable; }
    void setAudioOutput(const QString &id, const QString &port = {}) override;
    void setAudioOutputPort(const QString &id, const QString &port, OutputCompletion done) override;
    void suspendAudioOutput() override;
    void shutdown() override;
    void preloadNext(const PreloadRequest &request) override;
    void cancelPreload() override;
    void authorizeTransition(quint64 token) override;
    void finishAfterCurrent() override;
    void setEqualizer(const EqualizerSettings &settings) override;
    void setEffectsRack(const audio::EffectsRackSettings &settings) override;
    void setExtensionDspProgram(const ExtensionDspProgram &program) override;
    void setConvolution(const audio::RackConvolution &convolution) override;
    float gainReductionDb() const override;
    AudioSignalPath signalPath() const override { return m_signalPath; }
    void setSignalTelemetryEnabled(bool enabled) override;
    std::optional<audio::SignalTelemetry> takeSignalTelemetry() override;
    void setReplayGain(const ReplayGainSettings &settings) override;
    ReplayGainData replayGainData() const override { return m_replayGainData; }
    void updateReplayGainData(const QUrl &source, const ReplayGainData &data) override;
    bool resamplerBypassed() const override { return m_signalPath.resamplerBypassed; }
    int outputSampleRate() const override { return m_sampleRate; }

  private:
    friend class PcmOutputWorker;
    void dispatch(std::function<void(PcmOutputWorker &)> operation);
    std::shared_ptr<PcmCaptureBuffer> m_capture;
    std::unique_ptr<AudioOutputDevices> m_outputs;
    QThread m_thread;
    PcmOutputWorker *m_worker = nullptr;
    QUrl m_source;
    AudioMetadata m_metadata;
    ReplayGainData m_replayGainData;
    qint64 m_position = 0, m_duration = 0;
    quint64 m_generation = 0, m_deviceRevision = 0;
    double m_volume = .8;
    AudioSignalPath m_signalPath;
    bool m_seekable = false;
    bool m_injectedOutputAvailable = false;
    int m_sampleRate = 0;
};
} // namespace nekotune
