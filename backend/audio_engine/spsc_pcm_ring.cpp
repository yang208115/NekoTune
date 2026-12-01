#include "audio_engine/spsc_pcm_ring.h"

#include <algorithm>

namespace nekotune::audio {

void SpscPcmRing::prepare(std::size_t capacityFrames, std::size_t channels) {
    m_capacity = std::max<std::size_t>(1, capacityFrames);
    m_channels = std::max<std::size_t>(1, channels);
    m_samples.resize(m_capacity * m_channels);
    reset(0);
}

void SpscPcmRing::reset(std::uint64_t generation) noexcept {
    m_write.store(0, std::memory_order_relaxed);
    m_read.store(0, std::memory_order_relaxed);
    m_underruns.store(0, std::memory_order_relaxed);
    beginGeneration(generation);
}

void SpscPcmRing::beginGeneration(std::uint64_t generation) noexcept {
    // The writer publishes a coherent pair. Every field accessed by the reader is atomic.
    m_sequence.fetch_add(1);
    m_floor.store(m_write.load(std::memory_order_relaxed));
    m_generation.store(generation);
    m_sequence.fetch_add(1);
}

std::size_t SpscPcmRing::writableFrames() const noexcept {
    return m_capacity - (m_write.load(std::memory_order_relaxed) - m_read.load(std::memory_order_acquire));
}

std::size_t SpscPcmRing::queuedFrames() const noexcept {
    const auto read = m_read.load(std::memory_order_acquire);
    const auto write = m_write.load(std::memory_order_acquire);
    return write - std::min(write, std::max(read, m_floor.load(std::memory_order_relaxed)));
}

std::size_t SpscPcmRing::write(std::span<const float> samples, std::uint64_t generation) noexcept {
    if (generation != m_generation.load(std::memory_order_relaxed))
        return 0;
    const auto frames = std::min(samples.size() / m_channels, writableFrames());
    if (!frames)
        return 0;
    const auto write = m_write.load(std::memory_order_relaxed);
    const auto offset = write % m_capacity;
    const auto first = std::min(frames, m_capacity - offset) * m_channels;
    std::copy_n(samples.data(), first, m_samples.data() + offset * m_channels);
    std::copy_n(samples.data() + first, frames * m_channels - first, m_samples.data());
    m_write.store(write + frames, std::memory_order_release);
    return frames;
}

std::size_t SpscPcmRing::read(std::span<float> samples, std::uint64_t generation) noexcept {
    const auto sequence = m_sequence.load();
    if (sequence & 1)
        return 0;
    const auto floor = m_floor.load();
    const auto currentGeneration = m_generation.load();
    const auto read = std::max(m_read.load(std::memory_order_relaxed), floor);
    const auto write = m_write.load(std::memory_order_acquire);
    // A head published by the new writer generation cannot be consumed using
    // the old view, even if the subsequent copy would be silenced.
    if (m_sequence.load() != sequence)
        return 0;
    const auto frames = generation == currentGeneration ? std::min(samples.size() / m_channels, write - read) : 0;
    if (frames) {
        const auto offset = read % m_capacity;
        const auto first = std::min(frames, m_capacity - offset) * m_channels;
        std::copy_n(m_samples.data() + offset * m_channels, first, samples.data());
        std::copy_n(m_samples.data(), frames * m_channels - first, samples.data() + first);
    }
    m_read.store(read + frames, std::memory_order_release);
    if (m_sequence.load() == sequence)
        return frames;
    std::fill_n(samples.data(), frames * m_channels, 0.0f);
    return 0;
}

std::size_t SpscPcmRing::readOrSilence(std::span<float> samples, std::uint64_t generation) noexcept {
    const auto frames = read(samples, generation);
    std::fill(samples.begin() + frames * m_channels, samples.end(), 0.0f);
    m_underruns.fetch_add(samples.size() / m_channels - frames, std::memory_order_relaxed);
    return frames;
}

} // namespace nekotune::audio
