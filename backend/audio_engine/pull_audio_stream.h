#pragma once

#include "audio_engine/dsp_chain.h"
#include "audio_engine/spsc_pcm_ring.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace nekotune::audio {

// The player thread supplies PCM and consumes progress/capture. The
// device thread owns the fixed DSP stages and hardware queue accounting.
class PullAudioStream final {
  public:
    static constexpr std::size_t BlockFrames = 512;
    struct CaptureBlock {
        std::array<float, BlockFrames * 2> samples{};
        std::uint64_t firstFrame = 0;
        std::size_t frames = 0;
    };

    bool prepare(int rate, std::size_t capacity, std::size_t outputLatency, std::uint64_t generation,
                 const RackSettings &settings, std::size_t fadeInFrames = 0, bool sourceRack = false);
    // The rear rack's fixed latency is constant for a prepared stream.
    bool publish(const RackSettings &settings) noexcept {
        return settings.limiterEnabled == m_limiterEnabled && m_dsp.publish(settings);
    }
    void setPlaying(bool playing) noexcept;
    // One subscriber-side thread enables and drains observations. Device callbacks
    // never wait for it, and a fresh subscription cannot read an earlier session.
    void setTelemetryEnabled(bool enabled) noexcept;
    std::optional<SignalTelemetry> takeTelemetry() noexcept;
    RackStatus configuredRack() const noexcept { return m_dsp.configuredRack(); }
    void setVolume(float volume) noexcept { m_volume.store(volume, std::memory_order_relaxed); }
    void setCapture(bool capture) noexcept { m_capture.store(capture, std::memory_order_relaxed); }
    // Odd tokens denote active subscriptions. A producer must use the same
    // token for measuring and queuing PCM.
    std::uint64_t telemetrySubscription() const noexcept { return m_subscription.load(std::memory_order_acquire); }
    std::size_t write(std::span<const float> samples, std::uint64_t generation,
                      const DspObservation *source = nullptr, std::uint64_t subscription = 0) noexcept;
    void finishInput(std::uint64_t generation) noexcept;
    std::size_t writableFrames() const noexcept { return m_ring.writableFrames(); }
    std::size_t queuedFrames() const noexcept { return m_ring.queuedFrames(); }
    std::size_t dspLatency() const noexcept { return m_dspLatency; }
    float gainReductionDb() const noexcept {
        return m_playing.load(std::memory_order_acquire) ? m_gainReduction.load(std::memory_order_relaxed) : 0;
    }
    bool inputEnded() const noexcept { return m_inputEnded.load(std::memory_order_acquire); }
    bool drained() const noexcept { return m_drained.load(std::memory_order_acquire); }
    std::uint64_t audibleFrames() const noexcept { return m_audible.load(std::memory_order_acquire); }
    std::uint64_t underrunFrames() const noexcept { return m_underruns.load(std::memory_order_relaxed); }
    bool takeCapture(CaptureBlock &block) noexcept;
    // Returns whether the producer has new capacity, clock progress or drain to observe.
    bool pull(std::span<float> output) noexcept;

  private:
    struct ObservationBlock {
        DspObservation dsp;
        LevelStats levels;
        std::uint64_t subscription = 0, stream = 0;
    };

    struct SourceObservation {
        std::uint64_t first = 0, end = 0, subscription = 0;
        DspObservation dsp;
    };
    void readSourceObservation(std::size_t frames, ObservationBlock *observation) noexcept;

    std::array<SourceObservation, 128> m_sourceObservations{};
    std::atomic<std::uint64_t> m_sourceRead{0}, m_sourceWrite{0};
    std::uint64_t m_framesWritten = 0, m_framesRead = 0, m_lastSourceSubscription = 0, m_lastRackRevision = 0;
    bool m_sourceRack = false;

    void publishObservation(const ObservationBlock &block) noexcept;
    void capture(std::span<const float> samples, std::size_t frames) noexcept;
    void ageDeviceQueue(std::size_t valid, std::size_t total) noexcept;

    static_assert(std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);
    SpscPcmRing m_ring;
    DspChain m_dsp;
    std::vector<unsigned char> m_deviceQueue;
    std::size_t m_deviceOffset = 0, m_tail = 0, m_fadeIn = 0;
    std::size_t m_dspLatency = 0;
    bool m_limiterEnabled = false, m_ending = false, m_tailSubmitted = false;
    std::uint64_t m_generation = 0, m_submitted = 0, m_played = 0;
    std::atomic<bool> m_playing{false}, m_inputEnded{false}, m_drained{false}, m_capture{false};
    std::atomic<float> m_volume{1}, m_gainReduction{0};
    std::atomic<std::uint64_t> m_audible{0}, m_underruns{0}, m_captureRead{0}, m_captureWrite{0};
    std::array<CaptureBlock, 64> m_captureQueue{};
    // Single producer (device) and single consumer (IPC owner). Stream and
    // subscription revisions discard stale blocks without resetting live indices.
    std::array<ObservationBlock, 128> m_observations{};
    RackStatus m_lastObservedRack;
    std::atomic<std::uint64_t> m_observationRead{0}, m_observationWrite{0};
    std::atomic<std::uint64_t> m_subscription{0}, m_observationStream{0};
};

} // namespace nekotune::audio
