#pragma once

#include "audio_engine/signal_telemetry.h"
#include "domain/playback/replay_gain.h"
#include <QMap>

namespace nekotune {

struct DecodedSignalFormat {
    QString codec;
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
    bool stereoLayout = false;
    bool operator==(const DecodedSignalFormat &) const = default;
};

struct AudioSignalRoute {
    QString role;
    DecodedSignalFormat decoded;
    ReplayGainStatus replayGain;
    bool operator==(const AudioSignalRoute &) const = default;
};

struct ExtensionDspPathNode {
    QString id, name, error;
    bool operator==(const ExtensionDspPathNode &) const = default;
};

struct AudioSignalPath {
    bool supported = false;
    QList<AudioSignalRoute> routes;
    QString replayGainMode = QStringLiteral("off");
    audio::RackStatus rack;
    std::uint64_t rackRevision = 0;
    QMap<unsigned, ExtensionDspPathNode> extensionDsp;
    int limiterLookaheadFrames = 0;
    QString device, driver, outputMode;
    int outputSampleRate = 0, callbackSampleRate = 0;
    bool resamplerBypassed = false, mixing = false, stereoOutput = false;
    double volume = 1;

    bool dspActive() const noexcept { return rack.route != 0; }
    QStringList bitPerfectReasons() const;
    bool operator==(const AudioSignalPath &) const = default;
};

} // namespace nekotune
