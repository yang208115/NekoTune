#pragma once
#include "domain/playback/player_state.h"
#include "domain/result.h"
#include "domain/playback/audio_settings.h"
#include "domain/playback/audio_signal_path.h"
#include <functional>
#include <nekotune/sdk/pcm_provider.h>
#include <QObject>
#include <QList>
#include <QUrl>
namespace nekotune {
struct ExtensionDspProgram;
namespace audio { struct RackConvolution; }
struct AudioOutputPort {
    QString id;
    QString name;
    QString kind;
    bool available = true;
    bool operator==(const AudioOutputPort &) const = default;
};
struct AudioOutputDevice {
    QString id;
    QString name;
    bool isDefault = false;
    QList<AudioOutputPort> ports;
    QString activePortId;
    bool operator==(const AudioOutputDevice &) const = default;
};
/// These are decoder tags, which can be missing or arrive late.
/// They supplement library metadata for the current playback source.
/// User-edited title/artist override decoder values in the snapshot.
/// Album remains available for disambiguating online lyric versions.
struct AudioMetadata {
    QString title;
    QString artist;
    QString album;
};
struct PreloadRequest {
    QUrl source;
    quint64 token = 0;
    TransitionStrategy strategy = TransitionStrategy::Gapless;
    double crossfadeSeconds = 0;
};
/// Decoder-facing operations use milliseconds and normalized volume.
/// Signals report asynchronous state changes of the current source.
/// The backend owns decoding, not queue identity or navigation rules.
/// An empty URL releases the source after queue removal/shutdown.
/// stop() and clearing a source are intentionally separate actions.
/// Metadata and duration can arrive after loading has already begun.
/// The application coalesces them before automatic lyrics matching.
/// Fake implementations exercise navigation without audio hardware.
class IPlaybackBackend : public QObject {
    Q_OBJECT
  public:
    using QObject::QObject;
    virtual QString backendName() const { return QStringLiteral("qt"); }
    virtual BackendCapabilities backendCapabilities() const { return {}; }
    virtual bool supportsPcmCapture() const { return false; }
    virtual void setPcmCaptureEnabled(bool) {}
    virtual QVector<sdk::PcmBlock> takePcmBlocks() { return {}; }
    virtual void preloadNext(const PreloadRequest &) {}
    virtual void cancelPreload() {}
    virtual void authorizeTransition(quint64) {}
    virtual void finishAfterCurrent() {}
    virtual void setEqualizer(const EqualizerSettings &) {}
    virtual void setEffectsRack(const audio::EffectsRackSettings &) {}
    virtual void setExtensionDspProgram(const ExtensionDspProgram &) {}
    virtual void setConvolution(const audio::RackConvolution &) {}
    virtual float gainReductionDb() const { return 0; }
    virtual AudioSignalPath signalPath() const { return {}; }
    virtual void setSignalTelemetryEnabled(bool) {}
    virtual std::optional<audio::SignalTelemetry> takeSignalTelemetry() { return std::nullopt; }
    virtual void setReplayGain(const ReplayGainSettings &) {}
    virtual ReplayGainData replayGainData() const { return {}; }
    virtual void updateReplayGainData(const QUrl &, const ReplayGainData &) {}
    virtual bool resamplerBypassed() const { return false; }
    virtual int outputSampleRate() const { return 0; }
    virtual void setSource(const QUrl &url) = 0;
    virtual QUrl source() const = 0;
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void stop() = 0;
    virtual void seek(qint64 position) = 0;
    virtual bool seekable() const { return false; }
    virtual void setVolume(double volume) = 0;
    virtual void setPlaybackRate(double rate) = 0;
    virtual double playbackRate() const = 0;
    virtual bool supportsPlaybackRate() const = 0;
    virtual qint64 position() const = 0;
    virtual qint64 duration() const = 0;
    virtual double volume() const = 0;
    virtual AudioMetadata metadata() const = 0;
    virtual QList<AudioOutputDevice> audioOutputs() const = 0;
    virtual QString activeAudioOutputId() const = 0;
    virtual bool audioOutputAvailable() const = 0;
    // Receives a concrete device ID; an empty ID suspends output, never selects a fallback.
    virtual void setAudioOutput(const QString &deviceId, const QString &portId = {}) = 0;
    using OutputCompletion = std::function<void(Result<void>)>;
    virtual void setAudioOutputPort(const QString &, const QString &, OutputCompletion done) {
        done(failure("audio_output_port_unavailable", ErrorCode::Unavailable));
    }
    virtual void suspendAudioOutput() = 0;
    virtual void shutdown() { stop(); setSource({}); }
  signals:
    void backendChanged();
    void resamplerBypassChanged();
    void signalPathChanged();
    void replayGainChanged();
    void decoderFailure(const QString &message, bool fallbackEligible);
    void nextReady(quint64 token);
    void nextFailed(quint64 token, const QString &message);
    void nextTrackStarted(quint64 token);
    void sourceReleased(const QUrl &source);
    void stateChanged(nekotune::PlayerState state);
    void positionChanged(qint64 position);
    void seeked(qint64 position);
    void seekableChanged();
    void durationChanged(qint64 duration);
    void metadataChanged();
    void ended();
    void failed(const QString &message);
    void audioOutputsChanged();
    void audioOutputAvailabilityChanged(bool available);
    void audioOutputError(const QString &message);
};
} // namespace nekotune
