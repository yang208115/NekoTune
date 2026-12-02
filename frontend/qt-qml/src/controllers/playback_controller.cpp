#include "controllers/playback_controller.h"
#include "audio/eq_json.h"
#include "audio_engine/apo_preset.h"
#include <QFile>
#include <QJsonArray>
#include <QSaveFile>
PlaybackController::PlaybackController(IpcClient &client) : FeatureController(client) {
    connect(&client, &IpcClient::eventReceived, this, [this](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == "player.audio_telemetry") {
            if (m_acceptAudioTelemetry)
                applyAudioTelemetry(event.value("audio_telemetry").toObject().toVariantMap());
            return;
        }
        if (name.startsWith("player."))
            apply(event);
        else if (name == "server.connected")
            apply(event.value("data").toObject());
        if (name == "player.seeked")
            emit seeked(event.value("position").toInteger(), event.value("queue_id").toInt());
    });
    connect(&client, &IpcClient::connectedChanged, this, [this] {
        if (!m_telemetryViews.isEmpty())
            syncAudioTelemetry();
    });
    connect(&client, &IpcClient::responseReceived, this, [this](const QString &, const QJsonObject &data) {
        if ((data.contains("state") && data.contains("volume")) || data.contains("audio_settings"))
            apply(data);
    });
}
void PlaybackController::setAudioTelemetryVisible(QObject *view, bool visible) {
    if (!view || visible == m_telemetryViews.contains(view))
        return;
    if (visible) {
        m_telemetryViews.insert(view, connect(view, &QObject::destroyed, this, [this](QObject *removed) {
            setAudioTelemetryVisible(removed, false);
        }));
        if (m_telemetryViews.size() == 1)
            syncAudioTelemetry();
    } else {
        disconnect(m_telemetryViews.take(view));
        if (m_telemetryViews.isEmpty())
            syncAudioTelemetry();
    }
}

void PlaybackController::syncAudioTelemetry() {
    const auto revision = ++m_telemetryRequest;
    const bool enabled = !m_telemetryViews.isEmpty();
    m_acceptAudioTelemetry = false;
    applyAudioTelemetry({});
    if (m_client.connected()) {
        send("player.subscribe_audio_telemetry", {{"enabled", enabled}}, [this, revision, enabled](const auto &, const auto &error) {
            if (revision == m_telemetryRequest)
                m_acceptAudioTelemetry = enabled && error.isEmpty();
        }, false);
    }
}

void PlaybackController::applyAudioTelemetry(QVariantMap telemetry) {
    if (m_audioTelemetry != telemetry) {
        m_audioTelemetry = std::move(telemetry);
        emit audioTelemetryChanged();
    }
}

void PlaybackController::apply(const QJsonObject &data) {
    bool shuffleChanged = false;
    if (data.contains("shuffle_strategies")) {
        const auto strategies = data.value("shuffle_strategies").toArray().toVariantList();
        if (strategies != m_shuffleStrategies) { m_shuffleStrategies = strategies; shuffleChanged = true; }
    }
    if (data.contains("shuffle_strategy") && data.value("shuffle_strategy").toString() != m_shuffleStrategy) {
        m_shuffleStrategy = data.value("shuffle_strategy").toString();
        shuffleChanged = true;
    }
    if (data.contains("effective_shuffle_strategy") && data.value("effective_shuffle_strategy").toString() != m_effectiveShuffleStrategy) {
        m_effectiveShuffleStrategy = data.value("effective_shuffle_strategy").toString();
        shuffleChanged = true;
    }
    if (shuffleChanged) emit shuffleStrategiesChanged();
    if (data.contains("audio_settings") && m_audioSettings != data.value("audio_settings").toObject().toVariantMap()) {
        m_audioSettings = data.value("audio_settings").toObject().toVariantMap();
        emit audioSettingsChanged();
    }
    if (data.contains("playback_rate_supported") && m_playbackRateSupported != data.value("playback_rate_supported").toBool()) {
        m_playbackRateSupported = data.value("playback_rate_supported").toBool();
        emit playbackRateSupportedChanged();
    }
    if (data.contains("playback_rate") && m_playbackRate != data.value("playback_rate").toDouble()) {
        m_playbackRate = data.value("playback_rate").toDouble();
        emit playbackRateChanged();
    }
    if (data.contains("capabilities") && m_capabilities != data.value("capabilities").toObject().toVariantMap()) {
        m_capabilities = data.value("capabilities").toObject().toVariantMap();
        emit capabilitiesChanged();
    }
    // Events are partial patches, while status replies are full snapshots; omitted fields retain
    // their values, and an explicit zero volume must still be applied as mute.
    if (data.contains("playback_mode") && m_playbackMode != data.value("playback_mode").toString()) {
        m_playbackMode = data.value("playback_mode").toString();
        emit playbackModeChanged();
    }
    if (data.contains("state") && m_state != data.value("state").toString()) {
        m_state = data.value("state").toString();
        emit stateChanged();
    }
    if (data.contains("position") && m_position != data.value("position").toDouble()) {
        m_position = data.value("position").toDouble();
        emit positionChanged();
    }
    if (data.contains("duration") && m_duration != data.value("duration").toDouble()) {
        m_duration = data.value("duration").toDouble();
        emit durationChanged();
    }
    if (data.contains("volume") && m_volume != data.value("volume").toDouble()) {
        if (m_volume > 0)
            m_lastVolume = m_volume;
        m_volume = data.value("volume").toDouble();
        emit volumeChanged();
    }
    if (data.contains("song") && m_song != data.value("song").toObject().toVariantMap()) {
        m_song = data.value("song").toObject().toVariantMap();
        emit songChanged();
    }
}


void PlaybackController::setConvolution(const QVariantMap &settings) {
    const auto revision = ++m_convolutionRequest;
    send("player.set_convolution", QJsonObject::fromVariantMap(settings),
         [this, revision](const QJsonObject &, const QString &error) {
             if (revision == m_convolutionRequest)
                 emit convolutionEditFinished(error);
         }, false);
}

void PlaybackController::chooseConvolutionFile(const QUrl &file) {
    if (file.isLocalFile())
        setConvolution({{"path", file.toLocalFile()}});
    else
        emit convolutionEditFinished("convolution_invalid_path");
}

void PlaybackController::setDspRack(const QVariantMap &settings) {
    send("player.set_dsp_rack", QJsonObject::fromVariantMap(settings),
         [this](const QJsonObject &data, const QString &error) {
             if (error.isEmpty())
                 apply(data);
             emit dspRackEditFinished(error);
         }, false);
}

void PlaybackController::setExtensionDsp(const QVariantMap &settings) {
    send("player.set_extension_dsp", QJsonObject::fromVariantMap(settings),
         [this](const QJsonObject &data, const QString &error) {
             if (error.isEmpty())
                 apply(data);
             emit dspRackEditFinished(error);
         }, false);
}

void PlaybackController::previewParametricEqualizer(const QVariantMap &parameters) {
    send("player.preview_equalizer", {{"parametric", QJsonObject::fromVariantMap(parameters)}}, {}, false);
}

void PlaybackController::editParametricEqualizer(int revision, const QVariantMap &parameters) {
    send("player.set_equalizer", {{"mode", "parametric"}, {"parametric", QJsonObject::fromVariantMap(parameters)}},
         [this, revision](const QJsonObject &data, const QString &error) {
             if (error.isEmpty())
                 apply(data);
             emit equalizerEditFinished(revision, error);
         }, false);
}

QVariantList PlaybackController::equalizerResponse(const QVariantMap &parameters, int sampleRate) const {
    const auto json = QJsonObject::fromVariantMap(parameters);
    const auto bands = nekotune::parseEqBands(json.value("bands"));
    if (!bands)
        return {};
    const auto response = nekotune::audio::equalizerResponse(
        *bands, json.value("preamp_db").toDouble(), json.value("auto_headroom").toBool(), sampleRate, 160);
    QVariantList values;
    values.reserve(qsizetype(response.size()));
    for (double value : response)
        values.append(value);
    return values;
}

void PlaybackController::importEqualizerPreset(const QString &name, const QString &text) {
    send("player.import_equalizer_preset", {{"name", name}, {"text", text}},
         [this](const QJsonObject &data, const QString &error) {
             if (error.isEmpty())
                 apply(data);
             emit equalizerImportFinished(data.value("import").toObject().toVariantMap(), error);
         }, false);
}

void PlaybackController::saveEqualizerPreset(const QString &name, bool overwrite) {
    send("player.save_equalizer_preset", {{"name", name}, {"overwrite", overwrite}},
         [this](const QJsonObject &data, const QString &error) {
             if (error.isEmpty())
                 apply(data);
             emit equalizerSaveFinished(data.value("saved_name").toString(), error);
         }, false);
}

void PlaybackController::exportEqualizerPreset() {
    send("player.export_equalizer_preset", {}, [this](const QJsonObject &data, const QString &error) {
        emit equalizerExportFinished(data.value("text").toString(), error);
    }, false);
}

void PlaybackController::removeEqualizerPreset(const QString &name) {
    send("player.remove_equalizer_preset", {{"name", name}});
}

QVariantMap PlaybackController::readEqualizerFile(const QUrl &url) const {
    QFile input(url.toLocalFile());
    if (!url.isLocalFile() || !input.open(QIODevice::ReadOnly))
        return {{"ok", false}};
    const auto data = input.read(qint64(nekotune::audio::MaxApoTextSize) + 1);
    if (data.size() > qsizetype(nekotune::audio::MaxApoTextSize) || input.error() != QFileDevice::NoError)
        return {{"ok", false}};
    return {{"ok", true}, {"text", QString::fromUtf8(data)}};
}

bool PlaybackController::saveEqualizerFile(const QUrl &url, const QString &text) const {
    QSaveFile output(url.toLocalFile());
    const auto bytes = text.toUtf8();
    return url.isLocalFile() && output.open(QIODevice::WriteOnly) &&
           output.write(bytes) == bytes.size() && output.commit();
}
