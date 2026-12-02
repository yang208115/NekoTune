#include "domain/playback/audio_signal_path.h"

namespace nekotune {

QStringList AudioSignalPath::bitPerfectReasons() const {
    if (!supported)
        return {QStringLiteral("backend_unavailable")};
    QStringList reasons;
    if (routes.isEmpty())
        reasons << QStringLiteral("no_source");
    if (!outputSampleRate)
        reasons << QStringLiteral("output_closed");
    if (outputSampleRate && std::any_of(routes.begin(), routes.end(), [this](const auto &route) {
            return route.decoded.sampleRate != outputSampleRate || route.decoded.sampleRate != callbackSampleRate;
        }))
        reasons << QStringLiteral("sample_rate_mismatch");
    if (outputSampleRate && (!stereoOutput || std::any_of(routes.begin(), routes.end(), [](const auto &route) {
            return !route.decoded.stereoLayout;
        })))
        reasons << QStringLiteral("channel_layout_conversion");
    if (mixing)
        reasons << QStringLiteral("crossfade");
    if (std::any_of(routes.begin(), routes.end(), [](const auto &route) { return route.replayGain.gainDb != 0; }))
        reasons << QStringLiteral("replay_gain");
    if (dspActive())
        reasons << QStringLiteral("dsp_active");
    if (rack.limiterActive)
        reasons << QStringLiteral("limiter_enabled");
    if (volume != 1)
        reasons << QStringLiteral("volume");
    if (outputMode == QStringLiteral("shared"))
        reasons << QStringLiteral("shared_output");
    return reasons;
}

} // namespace nekotune
