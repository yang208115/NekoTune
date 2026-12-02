#pragma once
#include "domain/playback/audio_settings.h"
#include "domain/playback/audio_signal_path.h"
#include <QJsonObject>
namespace nekotune {
QJsonObject audioSignalPathJson(const AudioSignalPath &path);
QJsonObject audioTelemetryJson(const std::optional<audio::SignalTelemetry> &telemetry);
QJsonObject audioSettingsJson(const AudioSettings &settings);
Result<AudioSettings> parseAudioSettings(const QJsonObject &patch, AudioSettings settings = {});
} // namespace nekotune
