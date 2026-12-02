#pragma once
#include "infrastructure/playback/audio_decoder.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <span>
#include <thread>
#include <vector>
namespace nekotune {
// One decoder owns all FFmpeg input state. Native-rate stereo float samples are
// buffered so the render side can preserve one resampler across gapless sources.
class PcmDecoder final : public IAudioDecoder {
  public:
    // Zero selects the local-file (3 MiB) or network (8 MiB) buffer budget.
    PcmDecoder(QUrl source, qint64 seekMs = 0, size_t capacityBytes = 0, std::function<void()> wake = {});
    ~PcmDecoder() override;
    PcmDecoder(const PcmDecoder &) = delete;
    PcmDecoder &operator=(const PcmDecoder &) = delete;
    DecodedAudioInfo info() const override;
    size_t available() const override; // stereo frames
    size_t read(float *destination, size_t frames) override;
    void cancel() override;
    void updateReplayGainData(const ReplayGainData &analysis) override;

  private:
    void decode(qint64 seekMs);
    bool append(std::span<const float> samples);
    static int interrupted(void *self);
    std::atomic_bool m_cancelled{false};
    std::atomic<qint64> m_deadline{0};
    mutable std::mutex m_mutex;
    std::condition_variable m_space;
    DecodedAudioInfo m_info;
    std::optional<ReplayGainData> m_analysis;
    // Allocated before starting the decoder; neither thread reallocates PCM blocks.
    std::vector<float> m_buffer;
    size_t m_offset = 0, m_samples = 0;
    std::function<void()> m_wake;
    std::thread m_thread;
};
} // namespace nekotune
