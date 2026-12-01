#pragma once
#include "infrastructure/playback/pcm_renderer.h"
#include <algorithm>
#include <deque>
namespace nekotune {
// Submitted PCM is deliberately not the playback clock. A device (or a capture
// sink in tests) advances this clock only as it consumes submitted frames.
// Boundaries keep renderer frame indices. The DSP priming frames exist only
// in the device's frame count.
class PcmOutputClock final {
  public:
    void reset(qint64 latencyFrames = 0) {
        m_pending.clear();
        m_consumed = 0;
        m_latency = latencyFrames;
    }
    qint64 mediaFrame(qint64 consumed) const { return std::max<qint64>(0, consumed - m_latency); }
    void append(std::vector<PcmBoundary> boundaries) {
        for (auto &boundary : boundaries)
            m_pending.push_back(std::move(boundary));
    }
    bool transitionPending() const {
        return std::any_of(m_pending.begin(), m_pending.end(),
                           [](const auto &boundary) { return boundary.token != 0; });
    }
    std::vector<PcmBoundary> advance(qint64 consumed, bool drained = true) {
        m_consumed = std::max(m_consumed, consumed);
        std::vector<PcmBoundary> result;
        while (!m_pending.empty() && m_pending.front().frame <= m_consumed - m_latency &&
               (!m_pending.front().ended || drained)) {
            result.push_back(std::move(m_pending.front()));
            m_pending.pop_front();
        }
        return result;
    }

  private:
    qint64 m_consumed = 0;
    qint64 m_latency = 0;
    std::deque<PcmBoundary> m_pending;
};
} // namespace nekotune
