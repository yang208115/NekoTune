#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace nekotune::audio {

// One writer and one reader. Counts and cursors refer to interleaved frames.
class SpscPcmRing final {
  public:
    // Preparation and reset require both endpoints to be idle.
    void prepare(std::size_t capacityFrames, std::size_t channels);
    void reset(std::uint64_t generation) noexcept;
    // Writer only. The reader releases discarded storage on its next read.
    void beginGeneration(std::uint64_t generation) noexcept;

    std::size_t write(std::span<const float> samples, std::uint64_t generation) noexcept;
    std::size_t read(std::span<float> samples, std::uint64_t generation) noexcept;
    std::size_t readOrSilence(std::span<float> samples, std::uint64_t generation) noexcept;
    std::size_t writableFrames() const noexcept;
    std::size_t queuedFrames() const noexcept;
    std::uint64_t underrunFrames() const noexcept { return m_underruns.load(std::memory_order_relaxed); }

  private:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::vector<float> m_samples;
    std::size_t m_capacity = 0, m_channels = 1;
    alignas(64) std::atomic<std::uint64_t> m_write{0};
    alignas(64) std::atomic<std::uint64_t> m_read{0};
    std::atomic<std::uint64_t> m_sequence{0}, m_generation{0}, m_floor{0}, m_underruns{0};
};

} // namespace nekotune::audio
