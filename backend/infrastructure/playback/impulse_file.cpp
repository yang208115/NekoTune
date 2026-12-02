#include "infrastructure/playback/impulse_file.h"

#include <QFile>
#include <QFileInfo>

namespace nekotune {

Result<std::shared_ptr<const audio::PreparedImpulse>> loadImpulseFile(const ConvolutionSettings &settings, int rate,
                                                                       std::stop_token stop) {
    if (stop.stop_requested())
        return failure("convolution_cancelled", ErrorCode::Cancelled);
    if (!QFileInfo(settings.path).isFile())
        return failure("convolution_read_failed", ErrorCode::Unavailable);
    QFile file(settings.path);
    if (!file.open(QIODevice::ReadOnly))
        return failure("convolution_read_failed", ErrorCode::Unavailable);
    if (file.size() > qsizetype(audio::MaxImpulseFileBytes))
        return failure("convolution_too_long");
    const auto wav = file.read(audio::MaxImpulseFileBytes + 1);
    if (file.error() != QFileDevice::NoError)
        return failure("convolution_read_failed", ErrorCode::Unavailable);
    const auto result = audio::prepareImpulse(std::as_bytes(std::span(wav.constData(), std::size_t(wav.size()))),
                                              rate, settings.normalize, settings.trimDb, stop);
    switch (result.error) {
    case audio::ImpulseError::None: return result.impulse;
    case audio::ImpulseError::InvalidWave: return failure("convolution_invalid_wave");
    case audio::ImpulseError::UnsupportedWave: return failure("convolution_unsupported_wave");
    case audio::ImpulseError::NonFinite: return failure("convolution_non_finite");
    case audio::ImpulseError::TooLong: return failure("convolution_too_long");
    case audio::ImpulseError::UnsupportedRate: return failure("convolution_unsupported_rate");
    case audio::ImpulseError::Cancelled: return failure("convolution_cancelled", ErrorCode::Cancelled);
    }
    return failure("convolution_prepare_failed");
}

} // namespace nekotune
