#pragma once
#include "controllers/feature_controller.h"
#include <QHash>
#include <QUrl>
/// Maintains the frontend's authoritative playback snapshot from backend events and replies.
/// Events may omit fields, so absence preserves state while an explicit zero still updates it.
/// Commands send intent; they do not optimistically rewrite the confirmed mode or song.
/// Position and duration use milliseconds, while volume uses the normalized [0, 1] range.
/// The remembered positive volume provides mute restoration without another settings store.
class PlaybackController final : public FeatureController {
    Q_OBJECT
    Q_PROPERTY(QString playbackMode READ playbackMode NOTIFY playbackModeChanged)
    Q_PROPERTY(QVariantList shuffleStrategies READ shuffleStrategies NOTIFY shuffleStrategiesChanged)
    Q_PROPERTY(QString shuffleStrategy READ shuffleStrategy NOTIFY shuffleStrategiesChanged)
    Q_PROPERTY(QString effectiveShuffleStrategy READ effectiveShuffleStrategy NOTIFY shuffleStrategiesChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(double playbackRate READ playbackRate NOTIFY playbackRateChanged)
    Q_PROPERTY(bool playbackRateSupported READ playbackRateSupported NOTIFY playbackRateSupportedChanged)
    Q_PROPERTY(QVariantMap audioSettings READ audioSettings NOTIFY audioSettingsChanged)
    Q_PROPERTY(QVariantMap audioTelemetry READ audioTelemetry NOTIFY audioTelemetryChanged)
    Q_PROPERTY(QVariantMap song READ song NOTIFY songChanged)
    Q_PROPERTY(QVariantMap capabilities READ capabilities NOTIFY capabilitiesChanged)
  public:
    explicit PlaybackController(IpcClient &client);
    QString playbackMode() const { return m_playbackMode; }
    QVariantList shuffleStrategies() const { return m_shuffleStrategies; }
    QString shuffleStrategy() const { return m_shuffleStrategy; }
    QString effectiveShuffleStrategy() const { return m_effectiveShuffleStrategy; }
    QString state() const { return m_state; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    double volume() const { return m_volume; }
    double playbackRate() const { return m_playbackRate; }
    bool playbackRateSupported() const { return m_playbackRateSupported; }
    QVariantMap audioSettings() const { return m_audioSettings; }
    QVariantMap audioTelemetry() const { return m_audioTelemetry; }
    Q_INVOKABLE void setAudioTelemetryVisible(QObject *view, bool visible);
    QVariantMap song() const { return m_song; }
    QVariantMap capabilities() const { return m_capabilities; }
    /// Merge a partial event or complete status reply on the frontend thread.
    /// An explicit empty song object clears selection; an omitted song retains it.
    /// Each changed field emits its own notification without resetting unrelated models.
    void apply(const QJsonObject &data);
    Q_INVOKABLE void setPlaybackMode(const QString &mode) { send("player.set_playback_mode", {{"mode", mode}}); }
    Q_INVOKABLE void setShuffleStrategy(const QString &id) { send("player.set_shuffle_strategy", {{"id", id}}); }
    Q_INVOKABLE void playPath(const QString &path) {
        send("player.play", {{"path", IpcClient::normalizePath(path)}});
    }
    Q_INVOKABLE void play() { send("player.play"); }
    Q_INVOKABLE void togglePlayPause() { send("player.toggle_play_pause"); }
    Q_INVOKABLE void pause() { send("player.pause"); }
    Q_INVOKABLE void stop() { send("player.stop"); }
    Q_INVOKABLE void next() { send("player.next"); }
    Q_INVOKABLE void previous() { send("player.previous"); }
    Q_INVOKABLE void seek(double value) { send("player.seek", {{"position", value}}); }
    Q_INVOKABLE void setVolume(double value) { send("player.set_volume", {{"volume", value}}); }
    Q_INVOKABLE void setPlaybackRate(double value) { send("player.set_playback_rate", {{"rate", value}}); }
    Q_INVOKABLE void setCrossfade(double seconds) { send("player.set_transition", {{"crossfade_seconds", seconds}}); }
    Q_INVOKABLE void setConvolution(const QVariantMap &settings);
    Q_INVOKABLE void chooseConvolutionFile(const QUrl &file);
    Q_INVOKABLE void setDspRack(const QVariantMap &settings);
    Q_INVOKABLE void setExtensionDsp(const QVariantMap &settings);
    Q_INVOKABLE void setEqualizer(const QVariantMap &settings) { send("player.set_equalizer", QJsonObject::fromVariantMap(settings)); }
    Q_INVOKABLE void previewParametricEqualizer(const QVariantMap &parameters);
    Q_INVOKABLE void editParametricEqualizer(int revision, const QVariantMap &parameters);
    Q_INVOKABLE QVariantList equalizerResponse(const QVariantMap &parameters, int sampleRate) const;
    Q_INVOKABLE void importEqualizerPreset(const QString &name, const QString &text);
    Q_INVOKABLE void saveEqualizerPreset(const QString &name, bool overwrite = false);
    Q_INVOKABLE void exportEqualizerPreset();
    Q_INVOKABLE void removeEqualizerPreset(const QString &name);
    Q_INVOKABLE QVariantMap readEqualizerFile(const QUrl &url) const;
    Q_INVOKABLE bool saveEqualizerFile(const QUrl &url, const QString &text) const;
    Q_INVOKABLE void setReplayGain(const QVariantMap &settings) { send("player.set_replay_gain", QJsonObject::fromVariantMap(settings)); }
    Q_INVOKABLE void analyzeLoudness() { send("player.analyze_loudness"); }
    Q_INVOKABLE void cancelLoudnessAnalysis() { send("player.cancel_loudness_analysis"); }
    /// Mute is a normal zero-volume request, not a separate backend playback state.
    /// Unmuting restores the last observed positive value, with the default as a fallback.
    /// Confirmation still arrives through the ordinary volume event path.
    Q_INVOKABLE void toggleMute() { setVolume(m_volume > 0 ? 0 : (m_lastVolume > 0 ? m_lastVolume : .8)); }
  signals:
    void playbackModeChanged();
    void shuffleStrategiesChanged();
    void stateChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void playbackRateChanged();
    void playbackRateSupportedChanged();
    void songChanged();
    void audioSettingsChanged();
    void audioTelemetryChanged();
    void convolutionEditFinished(const QString &error);
    void dspRackEditFinished(const QString &error);
    void equalizerEditFinished(int revision, const QString &error);
    void equalizerImportFinished(const QVariantMap &report, const QString &error);
    void equalizerSaveFinished(const QString &name, const QString &error);
    void equalizerExportFinished(const QString &text, const QString &error);
    void capabilitiesChanged();
    void seeked(qint64 position, int queueId);

  private:
    void syncAudioTelemetry();
    void applyAudioTelemetry(QVariantMap telemetry);

    QHash<QObject *, QMetaObject::Connection> m_telemetryViews;
    QVariantMap m_audioTelemetry;
    quint64 m_telemetryRequest = 0, m_convolutionRequest = 0;
    bool m_acceptAudioTelemetry = false;
    QString m_playbackMode = "sequential";
    QVariantList m_shuffleStrategies{{QVariantMap{{"id", "shuffle_bag"}, {"name", "Shuffle bag"}}}};
    QString m_shuffleStrategy = "shuffle_bag", m_effectiveShuffleStrategy = "shuffle_bag";
    QString m_state = "stopped";
    double m_position = 0, m_duration = 0, m_volume = .8, m_lastVolume = .8;
    QVariantMap m_song;
    QVariantMap m_audioSettings;
    QVariantMap m_capabilities;
    double m_playbackRate = 1.0;
    bool m_playbackRateSupported = false;
};
