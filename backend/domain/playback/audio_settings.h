#pragma once
#include "audio_engine/apo_preset.h"
#include "audio_engine/effect_settings.h"
#include "audio_engine/eq_presets.h"
#include "domain/result.h"
#include "domain/playback/replay_gain.h"
#include "domain/playback/convolution_settings.h"
#include "domain/playback/extension_dsp_settings.h"
#include <QString>
#include <algorithm>
#include <array>
#include <optional>
#include <cmath>

namespace nekotune {
using audio::EqualizerFrequencies;
inline constexpr std::size_t MaxEqPresets = 24;
inline constexpr qsizetype MaxEqPresetName = 80;
enum class TransitionStrategy { Normal, Gapless, Crossfade };
struct BackendCapabilities {
    bool gapless = false;
    bool crossfade = false;
    bool equalizer = false;
    bool replayGain = false;
    bool effectsRack = false;
    bool operator==(const BackendCapabilities &) const = default;
};
struct ParametricEqualizer {
    audio::EqPreset preset;
    bool autoHeadroom = true;
    bool operator==(const ParametricEqualizer &) const = default;
};
struct NamedEqPreset {
    QString name;
    audio::EqPreset preset;
    bool operator==(const NamedEqPreset &) const = default;
};
struct EqualizerSettings {
    bool enabled = false;
    bool autoHeadroom = true;
    double preampDb = 0;
    std::array<double, EqualizerFrequencies.size()> gains{};
    bool parametricMode = false;
    std::optional<ParametricEqualizer> parametric;
    bool operator==(const EqualizerSettings &) const = default;
};
struct AudioSettings {
    double crossfadeSeconds = 0;
    EqualizerSettings equalizer;
    ReplayGainSettings replayGain;
    std::vector<NamedEqPreset> eqPresets;
    audio::EffectsRackSettings effectsRack;
    ConvolutionSettings convolution;
    ExtensionDspSettings extensionDsp;
    bool operator==(const AudioSettings &) const = default;
};
inline bool validEqGain(double gain) {
    return std::isfinite(gain) && std::abs(gain) <= 12;
}
inline bool validEqPreset(const audio::EqPreset &preset) {
    return validEqGain(preset.preampDb) && preset.bands.size() <= audio::MaxEqBands &&
           std::all_of(preset.bands.begin(), preset.bands.end(), audio::validEqBand);
}
inline Result<void> validateEqualizerSettings(const EqualizerSettings &equalizer) {
    if (!validEqGain(equalizer.preampDb))
        return failure("preamp_db must be between -12 and 12");
    for (double gain : equalizer.gains)
        if (!validEqGain(gain))
            return failure("EQ gains must be between -12 and 12");
    if (equalizer.parametric && !validEqPreset(equalizer.parametric->preset))
        return failure("Invalid parametric equalizer");
    return {};
}
inline Result<void> validateAudioSettings(const AudioSettings &settings) {
    if (settings.replayGain.mode != "off" && settings.replayGain.mode != "track" && settings.replayGain.mode != "album")
        return failure("ReplayGain mode must be off, track or album");
    if (!std::isfinite(settings.replayGain.preampDb) || std::abs(settings.replayGain.preampDb) > 12)
        return failure("ReplayGain preamp_db must be between -12 and 12");
    if (!std::isfinite(settings.crossfadeSeconds) || settings.crossfadeSeconds < 0 || settings.crossfadeSeconds > 12)
        return failure("crossfade_seconds must be between 0 and 12");
    if (const auto equalizer = validateEqualizerSettings(settings.equalizer); !equalizer)
        return equalizer;
    if (!audio::validEffectOrder(settings.effectsRack.order) || !audio::validEffects(settings.effectsRack.effects))
        return failure("Invalid DSP rack order or parameter range");
    if (const auto convolution = validateConvolutionSettings(settings.convolution); !convolution)
        return convolution;
    if (settings.eqPresets.size() > MaxEqPresets)
        return failure("Too many EQ presets");
    for (std::size_t i = 0; i < settings.eqPresets.size(); ++i) {
        const auto &preset = settings.eqPresets[i];
        if (preset.name.trimmed().isEmpty() || preset.name.size() > MaxEqPresetName || !validEqPreset(preset.preset))
            return failure("Invalid EQ preset");
        for (std::size_t previous = 0; previous < i; ++previous)
            if (preset.name.compare(settings.eqPresets[previous].name, Qt::CaseInsensitive) == 0)
                return failure("Duplicate EQ preset name");
    }
    return {};
}
inline bool hasBuiltinEqualizerPreset(const QString &name) {
    const auto utf8 = name.toUtf8();
    return audio::findBuiltinGraphicEqPreset({utf8.constData(), std::size_t(utf8.size())}) != nullptr;
}
inline std::array<double, EqualizerFrequencies.size()> equalizerPreset(const QString &name) {
    const auto utf8 = name.toUtf8();
    if (const auto *preset = audio::findBuiltinGraphicEqPreset({utf8.constData(), std::size_t(utf8.size())}))
        return preset->gains;
    return {};
}
} // namespace nekotune
