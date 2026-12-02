#pragma once
#include "domain/playback/audio_settings.h"
#include "domain/playback/audio_signal_path.h"
#include <QJsonObject>
namespace nekotune {
QJsonObject audioSignalPathJson(const AudioSignalPath &path);
QJsonObject audioTelemetryJson(const std::optional<audio::SignalTelemetry> &telemetry,
                               const AudioSignalPath &path = {});
QJsonObject convolutionStatusJson(const ConvolutionStatus &status);
Result<ConvolutionSettings> parseConvolutionSettings(const QJsonObject &patch, ConvolutionSettings settings);
QJsonObject audioSettingsJson(const AudioSettings &settings);
Result<AudioSettings> parseAudioSettings(const QJsonObject &patch, AudioSettings settings = {});
} // namespace nekotune
