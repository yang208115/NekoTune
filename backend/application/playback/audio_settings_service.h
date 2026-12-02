#pragma once
#include "application/playback/player_engine.h"
#include "audio_engine/convolution.h"
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>
namespace nekotune {
class AudioSettingsService final : public QObject {
    Q_OBJECT
  public:
    using Saver = std::function<bool(const AudioSettings &)>;
    using Impulse = std::shared_ptr<const audio::PreparedImpulse>;
    using ImpulseLoader = std::function<Result<Impulse>(const ConvolutionSettings &, int, std::stop_token)>;
    using ConvolutionCompletion = std::function<void(Result<void>)>;
    AudioSettingsService(IPlaybackBackend &backend, PlayerEngine &player, AudioSettings settings = {}, Saver save = {},
                         ImpulseLoader loadImpulse = {});
    ~AudioSettingsService() override;
    void shutdown();
    void updateConvolution(ConvolutionSettings settings, bool reload, ConvolutionCompletion done);
    ConvolutionStatus convolutionStatus() const;
    AudioSettings settings() const { return m_settings; }
    QString activeBackend() const { return m_backend.backendName(); }
    BackendCapabilities capabilities() const { return m_backend.backendCapabilities(); }
    bool restartRequired() const { return m_settings.backend != m_startupPreference; }
    float gainReductionDb() const { return m_backend.gainReductionDb(); }
    AudioSignalPath signalPath() const { return m_backend.signalPath(); }
    bool resamplerBypassed() const { return m_backend.resamplerBypassed(); }
    int sampleRate() const { return m_backend.outputSampleRate(); }
    Result<void> update(AudioSettings settings);
    void setExtensionDspCatalogue(QList<ExtensionDspDefinition> nodes);
    QVariantMap extensionDspStatus() const;
    Result<void> updateExtensionDsp(const QString &id, std::optional<bool> enabled, const QMap<QString, double> &values);
    Result<void> reorderExtensionDsp(const QStringList &order);
    Result<void> previewEqualizer(const EqualizerSettings &equalizer);
    struct EqImportResult {
        QString name;
        audio::ApoImport report;
    };
    Result<EqImportResult> importEqPreset(QString name, const QString &text);
    Result<void> loadEqPreset(const QString &name);
    Result<void> removeEqPreset(const QString &name);
    QString exportEqPreset() const;
    ReplayGainStatus replayGainStatus() const {
        return resolveReplayGain(m_settings.replayGain, m_backend.replayGainData(), capabilities().replayGain);
    }
    using AnalysisStarter = std::function<Result<void>(const QVector<int> &)>;
    void setAnalysisActions(AnalysisStarter start, std::function<void()> cancel) {
        m_startAnalysis = std::move(start); m_cancelAnalysis = std::move(cancel);
    }
    Result<void> startAnalysis(const QVector<int> &ids) {
        return m_startAnalysis ? m_startAnalysis(ids) : Result<void>(failure("Analysis unavailable", ErrorCode::Unavailable));
    }
    void cancelAnalysis() { if (m_cancelAnalysis) m_cancelAnalysis(); }
    LoudnessAnalysisStatus analysisStatus() const { return m_analysis; }
    void setAnalysisStatus(const LoudnessAnalysisStatus &status) { m_analysis = status; emit changed(); }
  signals:
    void changed();

  private:
    IPlaybackBackend &m_backend;
    PlayerEngine &m_player;
    AudioSettings m_settings;
    QString m_startupPreference;
    Saver m_save;
    QTimer m_eqPreviewTimer;
    std::optional<EqualizerSettings> m_eqPreview;
    void clearEqPreview();
    QStringList effectiveDspOrder() const;
    void publishExtensionDsp();
    QList<ExtensionDspDefinition> m_dspCatalogue;
    quint64 m_parameterRevision = 0;
    AnalysisStarter m_startAnalysis;
    std::function<void()> m_cancelAnalysis;
    LoudnessAnalysisStatus m_analysis;

    struct PendingImpulse {
        ConvolutionSettings settings;
        ConvolutionCompletion done;
        bool persist;
    };
    void refreshConvolution();
    void cancelImpulse();
    void startImpulse(PendingImpulse request, int rate);
    void completeImpulse(quint64 revision, Result<Impulse> result);
    Result<void> commitConvolution(const ConvolutionSettings &settings, Impulse impulse, bool persist);
    int convolutionRate() const { return sampleRate() > 0 ? sampleRate() : 48000; }

    ImpulseLoader m_loadImpulse;
    QThreadPool m_impulsePool;
    std::stop_source m_impulseStop;
    std::optional<PendingImpulse> m_pendingImpulse;
    Impulse m_preparedImpulse;
    ConvolutionStatus m_convolutionStatus;
    quint64 m_impulseRevision = 0;
    int m_impulseRate = 0;
    bool m_stopping = false;
};
} // namespace nekotune
