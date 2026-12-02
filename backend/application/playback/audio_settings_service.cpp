#include "application/playback/audio_settings_service.h"
namespace nekotune {
namespace {
audio::EqPreset legacyPreset(const EqualizerSettings &eq, int sampleRate) {
    auto bands = audio::legacyEqBands(eq.gains, sampleRate > 0 ? sampleRate : 48000);
    for (auto &band : bands)
        band.filter.q = std::clamp(band.filter.q, audio::MinEqQ, audio::MaxEqQ);
    return {eq.preampDb, {bands.begin(), bands.end()}};
}
void initializeParametric(EqualizerSettings &eq, int sampleRate) {
    if (eq.parametricMode && !eq.parametric)
        eq.parametric = ParametricEqualizer{legacyPreset(eq, sampleRate), eq.autoHeadroom};
}
} // namespace
AudioSettingsService::AudioSettingsService(IPlaybackBackend &backend, PlayerEngine &player, AudioSettings settings,
                                           Saver save, ImpulseLoader loadImpulse)
    : m_backend(backend), m_player(player), m_settings(std::move(settings)),
      m_save(std::move(save)), m_loadImpulse(std::move(loadImpulse)) {
    initializeParametric(m_settings.equalizer, sampleRate());
    m_player.setCrossfadeSeconds(m_settings.crossfadeSeconds);
    m_backend.setEqualizer(m_settings.equalizer);
    m_backend.setEffectsRack(m_settings.effectsRack);
    m_backend.setReplayGain(m_settings.replayGain);
    m_eqPreviewTimer.setSingleShot(true);
    m_eqPreviewTimer.setInterval(600);
    connect(&m_eqPreviewTimer, &QTimer::timeout, this, &AudioSettingsService::clearEqPreview);
    m_impulsePool.setMaxThreadCount(1);
    connect(&backend, &IPlaybackBackend::backendChanged, this, [this] {
        refreshConvolution();
        emit changed();
    });
    connect(&backend, &IPlaybackBackend::signalPathChanged, this, &AudioSettingsService::changed);
    connect(&backend, &IPlaybackBackend::replayGainChanged, this, &AudioSettingsService::changed);
    refreshConvolution();
}
Result<void> AudioSettingsService::update(AudioSettings settings) {
    initializeParametric(settings.equalizer, sampleRate());
    if (!m_settings.extensionDsp.order.isEmpty() && settings.extensionDsp.order == m_settings.extensionDsp.order &&
        settings.effectsRack.order != m_settings.effectsRack.order && audio::validEffectOrder(settings.effectsRack.order)) {
        // A legacy rack update changes only the relative order of built-ins.
        // Keep positions belonging to plugins that are temporarily absent.
        for (const auto &id : effectiveDspOrder())
            if (!settings.extensionDsp.order.contains(id))
                settings.extensionDsp.order.append(id);
        auto builtin = settings.effectsRack.order.begin();
        for (auto &id : settings.extensionDsp.order) {
            if (std::find(BuiltinDspIds.begin(), BuiltinDspIds.end(), id) == BuiltinDspIds.end())
                continue;
            const auto effect = std::find(audio::BuiltinEffectOrder.begin(), audio::BuiltinEffectOrder.end(), *builtin++);
            if (effect != audio::BuiltinEffectOrder.end())
                id = BuiltinDspIds[std::size_t(effect - audio::BuiltinEffectOrder.begin())];
        }
    }
    auto valid = validateAudioSettings(settings);
    if (!valid)
        return valid;
    if (settings.convolution != m_settings.convolution)
        return failure("Use player.set_convolution to change the impulse response");
    if (settings == m_settings) {
        clearEqPreview();
        return {};
    }
    if (m_save && !m_save(settings)) {
        clearEqPreview();
        return failure("Unable to save audio settings", ErrorCode::Storage);
    }
    const bool equalizerChanged = m_eqPreview || settings.equalizer != m_settings.equalizer;
    const bool rackChanged = settings.effectsRack != m_settings.effectsRack;
    const bool dspChanged = settings.extensionDsp != m_settings.extensionDsp;
    m_eqPreview.reset();
    m_eqPreviewTimer.stop();
    m_settings = std::move(settings);
    m_player.setCrossfadeSeconds(m_settings.crossfadeSeconds);
    if (equalizerChanged)
        m_backend.setEqualizer(m_settings.equalizer);
    if (rackChanged)
        m_backend.setEffectsRack(m_settings.effectsRack);
    if (dspChanged || (rackChanged && !m_dspCatalogue.isEmpty()))
        publishExtensionDsp();
    m_backend.setReplayGain(m_settings.replayGain);
    emit changed();
    return {};
}

Result<void> AudioSettingsService::previewEqualizer(const EqualizerSettings &equalizer) {
    if (!capabilities().equalizer)
        return failure("Equalizer unavailable", ErrorCode::Unavailable);
    if (!equalizer.parametricMode || !equalizer.parametric)
        return failure("Parametric settings required");
    if (const auto valid = validateEqualizerSettings(equalizer); !valid)
        return valid;
    if (m_eqPreview != equalizer) {
        m_eqPreview = equalizer;
        m_backend.setEqualizer(equalizer);
    }
    m_eqPreviewTimer.start();
    return {};
}

void AudioSettingsService::clearEqPreview() {
    if (!m_eqPreview)
        return;
    m_eqPreview.reset();
    m_eqPreviewTimer.stop();
    m_backend.setEqualizer(m_settings.equalizer);
}

Result<AudioSettingsService::EqImportResult> AudioSettingsService::importEqPreset(QString name, const QString &text) {
    name = name.trimmed();
    if (name.isEmpty() || name.size() > MaxEqPresetName)
        return failure("Preset name must contain 1 to 80 characters");
    const auto bytes = text.toUtf8();
    if (bytes.size() > qsizetype(audio::MaxApoTextSize))
        return failure("EQ preset text is too large");
    auto report = audio::parseApoPreset({bytes.constData(), std::size_t(bytes.size())});
    if (!report.hasPreamp && report.preset.bands.empty())
        return EqImportResult{{}, std::move(report)};
    if (m_settings.eqPresets.size() == MaxEqPresets)
        return failure("The EQ preset library is full");
    const auto exists = [this](const QString &candidate) {
        return std::any_of(m_settings.eqPresets.begin(), m_settings.eqPresets.end(), [&](const auto &entry) {
            return candidate.compare(entry.name, Qt::CaseInsensitive) == 0;
        });
    };
    auto unique = name;
    for (int i = 2; exists(unique); ++i) {
        const auto suffix = QStringLiteral(" (%1)").arg(i);
        unique = name.left(MaxEqPresetName - suffix.size()) + suffix;
    }
    auto next = m_settings;
    next.eqPresets.push_back({unique, report.preset});
    next.equalizer.parametric = ParametricEqualizer{report.preset, false};
    next.equalizer.parametricMode = true;
    if (const auto result = update(std::move(next)); !result)
        return result.error();
    return EqImportResult{std::move(unique), std::move(report)};
}

Result<QString> AudioSettingsService::saveEqPreset(QString name, bool overwrite) {
    name = name.trimmed();
    if (name.isEmpty() || name.size() > MaxEqPresetName)
        return failure("Preset name must contain 1 to 80 characters");
    const auto &eq = m_settings.equalizer;
    const auto currentPreset = eq.parametricMode && eq.parametric ? eq.parametric->preset : legacyPreset(eq, sampleRate());
    if (!validEqPreset(currentPreset))
        return failure("Invalid parametric equalizer");
    auto next = m_settings;
    if (overwrite) {
        for (auto &entry : next.eqPresets) {
            if (name.compare(entry.name, Qt::CaseInsensitive) == 0) {
                entry.preset = currentPreset;
                const QString savedName = entry.name;
                if (const auto result = update(std::move(next)); !result)
                    return result.error();
                return savedName;
            }
        }
    }
    if (m_settings.eqPresets.size() >= MaxEqPresets)
        return failure("The EQ preset library is full");
    const auto exists = [this](const QString &candidate) {
        return std::any_of(m_settings.eqPresets.begin(), m_settings.eqPresets.end(), [&](const auto &entry) {
            return candidate.compare(entry.name, Qt::CaseInsensitive) == 0;
        });
    };
    auto unique = name;
    for (int i = 2; exists(unique); ++i) {
        const auto suffix = QStringLiteral(" (%1)").arg(i);
        unique = name.left(MaxEqPresetName - suffix.size()) + suffix;
    }
    next.eqPresets.push_back({unique, currentPreset});
    if (const auto result = update(std::move(next)); !result)
        return result.error();
    return unique;
}

Result<void> AudioSettingsService::loadEqPreset(const QString &name) {
    const auto it = std::find_if(m_settings.eqPresets.begin(), m_settings.eqPresets.end(),
                                 [&](const auto &entry) { return entry.name == name; });
    if (it == m_settings.eqPresets.end())
        return failure("Unknown EQ preset");
    auto next = m_settings;
    next.equalizer.parametric = ParametricEqualizer{it->preset, false};
    next.equalizer.parametricMode = true;
    return update(std::move(next));
}

Result<void> AudioSettingsService::removeEqPreset(const QString &name) {
    auto next = m_settings;
    if (!std::erase_if(next.eqPresets, [&](const auto &entry) { return entry.name == name; }))
        return failure("Unknown EQ preset");
    return update(std::move(next));
}

QString AudioSettingsService::exportEqPreset() const {
    const auto &eq = m_settings.equalizer;
    const auto preset = eq.parametricMode && eq.parametric ? eq.parametric->preset : legacyPreset(eq, sampleRate());
    return QString::fromStdString(audio::exportApoPreset(preset));
}
} // namespace nekotune
