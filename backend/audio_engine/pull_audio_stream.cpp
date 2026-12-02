#include "audio_engine/pull_audio_stream.h"

#include <algorithm>

namespace nekotune::audio {

bool PullAudioStream::prepare(int rate, std::size_t capacity, std::size_t outputLatency,
                              std::uint64_t generation, const RackSettings &settings, std::size_t fadeInFrames, bool sourceRack) {
    m_observationStream.fetch_add(1, std::memory_order_release);
    m_ring.prepare(capacity, 2);
    m_ring.reset(generation);
    m_sourceRack = sourceRack;
    m_sourceRead = m_sourceWrite = m_framesWritten = m_framesRead = m_lastSourceSubscription = m_lastRackRevision = 0;
    m_dsp.prepare(rate, BlockFrames, 2);
    if (!m_dsp.publish(settings))
        return false;
    m_lastObservedRack = m_dsp.configuredRack();
    m_limiterEnabled = settings.limiterEnabled;
    m_dspLatency = m_limiterEnabled ? m_dsp.lookaheadLatencyFrames() : 0;
    m_tail = 0;
    m_deviceQueue.assign(outputLatency, 0);
    m_deviceOffset = m_submitted = m_played = 0;
    m_fadeIn = fadeInFrames;
    m_ending = m_tailSubmitted = false;
    m_generation = generation;
    m_playing = m_inputEnded = m_drained = false;
    m_gainReduction.store(0, std::memory_order_relaxed);
    m_audible = m_underruns = m_captureRead = m_captureWrite = 0;
    return true;
}

void PullAudioStream::setPlaying(bool playing) noexcept {
    if (m_playing.exchange(playing, std::memory_order_acq_rel) && !playing)
        m_observationStream.fetch_add(1, std::memory_order_release);
}

void PullAudioStream::setTelemetryEnabled(bool enabled) noexcept {
    const auto subscription = m_subscription.load(std::memory_order_relaxed);
    if (bool(subscription & 1) == enabled)
        return;
    m_subscription.store(subscription + 1, std::memory_order_release);
    m_observationRead.store(m_observationWrite.load(std::memory_order_acquire), std::memory_order_release);
}

void PullAudioStream::publishObservation(const ObservationBlock &block) noexcept {
    const auto write = m_observationWrite.load(std::memory_order_relaxed);
    if (write - m_observationRead.load(std::memory_order_acquire) >= m_observations.size())
        return;
    m_observations[write % m_observations.size()] = block;
    m_observationWrite.store(write + 1, std::memory_order_release);
}

std::optional<SignalTelemetry> PullAudioStream::takeTelemetry() noexcept {
    const auto subscription = m_subscription.load(std::memory_order_relaxed);
    const auto stream = m_observationStream.load(std::memory_order_acquire);
    auto read = m_observationRead.load(std::memory_order_relaxed);
    const auto write = m_observationWrite.load(std::memory_order_acquire);
    LevelStats levels;
    SignalTelemetry telemetry;
    for (; read != write; ++read) {
        const auto &block = m_observations[read % m_observations.size()];
        if (block.subscription != subscription || block.stream != stream)
            continue;
        levels.peak = std::max(levels.peak, block.levels.peak);
        levels.sumSquares += block.levels.sumSquares;
        levels.samples += block.levels.samples;
        telemetry.dsp.rack = block.dsp.rack;
        telemetry.dsp.rackRevision = block.dsp.rackRevision;
        telemetry.dsp.compressorGainReductionDb = std::max(telemetry.dsp.compressorGainReductionDb,
                                                            block.dsp.compressorGainReductionDb);
        telemetry.dsp.limiterGainReductionDb = std::max(telemetry.dsp.limiterGainReductionDb,
                                                         block.dsp.limiterGainReductionDb);
        telemetry.dsp.headroomEngaged |= block.dsp.headroomEngaged;
        telemetry.dsp.preLimiterOverload |= block.dsp.preLimiterOverload;
    }
    m_observationRead.store(read, std::memory_order_release);
    if (!levels.samples || !(subscription & 1) || !m_playing.load(std::memory_order_acquire) ||
        stream != m_observationStream.load(std::memory_order_acquire))
        return std::nullopt;
    telemetry.peak = levels.peak;
    telemetry.rms = levels.rms();
    telemetry.clipped = levels.peak > 1;
    return telemetry;
}

std::size_t PullAudioStream::write(std::span<const float> samples, std::uint64_t generation,
                                   const DspObservation *source, std::uint64_t subscription) noexcept {
    if (inputEnded() || generation != m_generation || samples.size() % 2)
        return 0;
    const auto frames = std::min(samples.size() / 2, writableFrames());
    if (m_sourceRack && frames) {
        if (source && (subscription & 1) && subscription == telemetrySubscription()) {
            const auto write = m_sourceWrite.load(std::memory_order_relaxed);
            if (write - m_sourceRead.load(std::memory_order_acquire) < m_sourceObservations.size()) {
                m_sourceObservations[write % m_sourceObservations.size()] =
                    {m_framesWritten, m_framesWritten + frames, subscription, *source};
                m_sourceWrite.store(write + 1, std::memory_order_release);
            }
        }
        m_framesWritten += frames;
    }
    // Publish sideband before making its PCM visible to the consumer.
    return m_ring.write(samples.first(frames * 2), generation);
}

void PullAudioStream::readSourceObservation(std::size_t frames, ObservationBlock *observation) noexcept {
    const auto end = m_framesRead + frames;
    auto read = m_sourceRead.load(std::memory_order_relaxed);
    const auto write = m_sourceWrite.load(std::memory_order_acquire);
    for (; read != write; ++read) {
        const auto &entry = m_sourceObservations[read % m_sourceObservations.size()];
        if (entry.first >= end)
            break;
        if (observation && entry.end > m_framesRead && entry.subscription == observation->subscription) {
            auto &dsp = observation->dsp;
            dsp.rack = entry.dsp.rack;
            dsp.rackRevision = entry.dsp.rackRevision;
            dsp.rack.limiterActive = m_limiterEnabled;
            dsp.compressorGainReductionDb = std::max(dsp.compressorGainReductionDb, entry.dsp.compressorGainReductionDb);
            dsp.headroomEngaged |= entry.dsp.headroomEngaged;
            dsp.preLimiterOverload |= entry.dsp.preLimiterOverload;
        }
        if (entry.end > end)
            break;
    }
    m_sourceRead.store(read, std::memory_order_release);
    m_framesRead = end;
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
    std::optional<ObservationBlock> observation;
    if (playing) {
        const auto subscription = m_subscription.load(std::memory_order_acquire);
        if (subscription & 1) {
            observation.emplace();
            observation->subscription = subscription;
            observation->stream = m_observationStream.load(std::memory_order_acquire);
            if (m_sourceRack && m_lastSourceSubscription != subscription) {
                m_lastObservedRack = {};
                m_lastObservedRack.limiterActive = m_limiterEnabled;
                m_lastSourceSubscription = subscription;
                m_lastRackRevision = 0;
            }
            observation->dsp.rack = m_lastObservedRack;
            observation->dsp.rackRevision = m_lastRackRevision;
        }
    }
    float peakReduction = 0;
    while (output.size() >= 2) {
        const auto frames = std::min(output.size() / 2, BlockFrames);
        auto block = output.first(frames * 2);
        std::size_t valid = 0;
        if (playing && !m_tailSubmitted) {
            const auto process = [&](std::size_t start, std::size_t count) {
                if (!count)
                    return;
                if (m_sourceRack && observation) {
                    DspObservation fixed;
                    m_dsp.processBlock(block, start, count, &fixed);
                    observation->dsp.preLimiterOverload |= fixed.preLimiterOverload;
                    observation->dsp.limiterGainReductionDb = std::max(observation->dsp.limiterGainReductionDb,
                                                                       fixed.limiterGainReductionDb);
                } else {
                    m_dsp.processBlock(block, start, count, observation ? &observation->dsp : nullptr);
                }
                peakReduction = std::max(peakReduction, m_dsp.gainReductionDb());
            };
            if (!m_ending) {
                valid = m_ring.read(block, m_generation);
                const bool ended = inputEnded();
                if (ended && valid < frames) {
                    // Observing EOF also acquires the last producer write.
                    valid += m_ring.read(block.subspan(valid * 2), m_generation);
                }
                if (m_sourceRack && valid)
                    readSourceObservation(valid, observation ? &*observation : nullptr);
                process(0, valid);
                if (ended && m_ring.queuedFrames() == 0) {
                    m_ending = true;
                    m_tail = m_dspLatency + m_dsp.convolutionTailFrames();
                } else if (!ended && valid < frames) {
                    m_underruns.fetch_add(frames - valid, std::memory_order_relaxed);
                }
            }
            if (m_ending) {
                const auto tail = std::min(m_tail, frames - valid);
                std::fill_n(block.data() + valid * 2, tail * 2, 0.0f);
                process(valid, tail);
                valid += tail;
                m_tail -= tail;
                m_tailSubmitted = m_tail == 0;
            }
            if (valid) {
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
        if (observation)
            observation->levels.observe(block);
        ageDeviceQueue(valid, frames);
        output = output.subspan(block.size());
    }
    if (!output.empty())
        output.front() = 0;
    if (observation && observation->levels.samples) {
        m_lastObservedRack = observation->dsp.rack;
        m_lastRackRevision = observation->dsp.rackRevision;
        publishObservation(*observation);
    }
    m_gainReduction.store(peakReduction, std::memory_order_relaxed);
    m_audible.store(m_played, std::memory_order_release);
    const bool justDrained = !wasDrained && m_tailSubmitted && m_played == m_submitted;
    if (justDrained)
        m_drained.store(true, std::memory_order_release);
    return justDrained || playedBefore != m_played || submittedBefore != m_submitted;
}

} // namespace nekotune::audio
