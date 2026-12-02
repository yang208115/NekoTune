#pragma once
#include "domain/playback/playback_backend.h"
#include <cstddef>
#include <utility>

namespace nekotune {
struct DecodedAudioInfo {
    int sampleRate = 0;
    qint64 durationMs = 0;
    qint64 decodedFrames = 0;
    bool stereoLayout = false;
    QString codec;
    int channels = 0, bitDepth = 0;
    bool seekable = false;
    bool ready = false;
    bool eof = false;
    bool fallbackEligible = false;
    QString error;
    AudioMetadata metadata;
    ReplayGainData replayGain;
};
// Native-rate interleaved stereo float at the decode/render boundary.
class IAudioDecoder {
  public:
    explicit IAudioDecoder(QUrl url) : source(std::move(url)) {}
    virtual ~IAudioDecoder() = default;
    virtual DecodedAudioInfo info() const = 0;
    virtual std::size_t available() const = 0;
    virtual std::size_t read(float *destination, std::size_t frames) = 0;
    virtual void cancel() = 0;
    virtual void updateReplayGainData(const ReplayGainData &analysis) = 0;
    const QUrl source;
};
} // namespace nekotune
