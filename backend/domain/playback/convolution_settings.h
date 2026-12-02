#pragma once

#include "domain/result.h"

#include <QDir>
#include <QString>
#include <cmath>

namespace nekotune {

struct ConvolutionSettings {
    QString path;
    bool enabled = false, normalize = true;
    double trimDb = 0, mix = 1;
    bool operator==(const ConvolutionSettings &) const = default;

    bool sameImpulse(const ConvolutionSettings &other) const {
        return path == other.path && normalize == other.normalize && trimDb == other.trimDb;
    }
};

inline Result<void> validateConvolutionSettings(const ConvolutionSettings &settings) {
    if ((!settings.path.isEmpty() && !QDir::isAbsolutePath(settings.path)) ||
        settings.path.startsWith(QLatin1Char(':')) || settings.path.size() > 4096 || settings.path.contains(QChar::Null))
        return failure("convolution_invalid_path");
    if (settings.enabled && settings.path.isEmpty())
        return failure("convolution_missing_path");
    if (!std::isfinite(settings.trimDb) || settings.trimDb < -24 || settings.trimDb > 6 ||
        !std::isfinite(settings.mix) || settings.mix < 0 || settings.mix > 1)
        return failure("convolution_invalid_parameters");
    return {};
}

struct ConvolutionStatus {
    QString state = QStringLiteral("empty");
    QString error, pendingPath;
    int sampleRate = 0;
    unsigned channels = 0;
    std::size_t taps = 0;
};

} // namespace nekotune
