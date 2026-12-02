#include "audio_engine/pull_audio_stream.h"

#include <algorithm>

namespace nekotune::audio {

bool PullAudioStream::prepare(int rate, std::size_t capacity, std::size_t outputLatency,
                              std::uint64_t generation, const RackSettings &settings, std::size_t fadeInFrames) {
    m_ring.prepare(capacity, 2);
    m_ring.reset(generation);
    m_dsp.prepare(rate, BlockFrames, 2);
    if (!m_dsp.publish(settings))
        return false;
    m_limiterEnabled = settings.limiterEnabled;
    m_dspLatency = m_limiterEnabled ? m_dsp.lookaheadLatencyFrames() : 0;
    m_tail = m_dspLatency;
    m_deviceQueue.assign(outputLatency, 0);
    m_deviceOffset = m_submitted = m_played = 0;
    m_fadeIn = fadeInFrames;
    m_tailSubmitted = false;
    m_generation = generation;
    m_playing = m_inputEnded = m_drained = false;
    m_gainReduction.store(0, std::memory_order_relaxed);
    m_audible = m_underruns = m_captureRead = m_captureWrite = 0;
    return true;
}

std::size_t PullAudioStream::write(std::span<const float> samples, std::uint64_t generation) noexcept {
    return inputEnded() ? 0 : m_ring.write(samples, generation);
}

void PullAudioStream::finishInput(std::uint64_t generation) noexcept {
    if (m_generation == generation)
        m_inputEnded.store(true, std::memory_order_release);
}

void PullAudioStream::capture(std::span<const float> samples, std::size_t frames) noexcept {
    if (!frames || !m_capture.load(std::memory_order_relaxed))
        return;
    const auto write = m_captureWrite.load(std::memory_order_relaxed);
    if (write - m_captureRead.load(std::memory_order_acquire) >= m_captureQueue.size())
        return;
    auto &block = m_captureQueue[write % m_captureQueue.size()];
    block.firstFrame = m_submitted;
    block.frames = frames;
    std::copy_n(samples.data(), frames * 2, block.samples.data());
    m_captureWrite.store(write + 1, std::memory_order_release);
}

bool PullAudioStream::takeCapture(CaptureBlock &block) noexcept {
    const auto read = m_captureRead.load(std::memory_order_relaxed);
    if (read == m_captureWrite.load(std::memory_order_acquire))
        return false;
    block = m_captureQueue[read % m_captureQueue.size()];
    m_captureRead.store(read + 1, std::memory_order_release);
    return true;
}

void PullAudioStream::ageDeviceQueue(std::size_t valid, std::size_t total) noexcept {
    // Distinguish audible PCM and intentional DSP tail from starvation/pause
    // padding, which must never move the media clock.
    if (m_deviceQueue.empty()) {
        m_played += valid;
    } else {
        for (std::size_t i = 0; i < total; ++i) {
            m_played += m_deviceQueue[m_deviceOffset];
            m_deviceQueue[m_deviceOffset] = i < valid;
            if (++m_deviceOffset == m_deviceQueue.size())
                m_deviceOffset = 0;
        }
    }
    m_submitted += valid;
}

bool PullAudioStream::pull(std::span<float> output) noexcept {
    const bool playing = m_playing.load(std::memory_order_acquire);
    const auto volume = m_volume.load(std::memory_order_relaxed);
    const auto playedBefore = m_played;
    const auto submittedBefore = m_submitted;
    const bool wasDrained = drained();
    float peakReduction = 0;
    while (output.size() >= 2) {
        const auto frames = std::min(output.size() / 2, BlockFrames);
        auto block = output.first(frames * 2);
        std::size_t valid = 0;
        if (playing && !m_tailSubmitted) {
            valid = m_ring.read(block, m_generation);
            if (inputEnded()) {
                if (valid < frames) {
                    // Acquiring EOF also acquires the last write. Check for
                    // new input once more before initializing the DSP tail.
                    valid += m_ring.read(block.subspan(valid * 2), m_generation);
                    const auto tail = std::min(m_tail, frames - valid);
                    std::fill_n(block.data() + valid * 2, tail * 2, 0.0f);
                    valid += tail;
                    m_tail -= tail;
                }
                m_tailSubmitted = m_tail == 0 && m_ring.queuedFrames() == 0;
            } else if (valid < frames) {
                m_underruns.fetch_add(frames - valid, std::memory_order_relaxed);
            }
            if (valid) {
                m_dsp.processBlock(block, 0, valid);
                peakReduction = std::max(peakReduction, m_dsp.gainReductionDb());
                // Fade in audible samples after a disruptive seek/device reopen.
                for (std::size_t i = 0; m_fadeIn && i < valid; ++i) {
                    const auto frame = m_submitted + i;
                    const auto latency = dspLatency();
                    if (frame >= latency) {
                        const auto fade = float(frame - latency) / float(m_fadeIn);
                        if (fade >= 1)
                            m_fadeIn = 0;
                        else {
                            block[i * 2] *= fade;
                            block[i * 2 + 1] *= fade;
                        }
                    }
                }
                for (auto &sample : block.first(valid * 2))
                    sample *= volume;
                capture(block, valid);
            }
        }
        std::fill(block.begin() + valid * 2, block.end(), 0.0f);
        ageDeviceQueue(valid, frames);
        output = output.subspan(block.size());
    }
    if (!output.empty())
        output.front() = 0;
    m_gainReduction.store(peakReduction, std::memory_order_relaxed);
    m_audible.store(m_played, std::memory_order_release);
    const bool justDrained = !wasDrained && m_tailSubmitted && m_played == m_submitted;
    if (justDrained)
        m_drained.store(true, std::memory_order_release);
    return justDrained || playedBefore != m_played || submittedBefore != m_submitted;
}

} // namespace nekotune::audio
