#include "audio_engine/extension_dsp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace nekotune::audio {
namespace {
using Clock = std::chrono::steady_clock;
constexpr unsigned TimeoutLimit = 3;
}

struct ExtensionDspLane::State {
    enum class Job { Idle, Pending, Running, Complete };
    explicit State(std::unique_ptr<sdk::IDspNode> impl) : node(std::move(impl)) {}

    std::unique_ptr<sdk::IDspNode> node;
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<bool> revoked{false};
    std::atomic<ExtensionDspFault> fault{ExtensionDspFault::None};
    Job job = Job::Idle;
    std::array<float, ExtensionDspBlockFrames * 2> scratch{};
    sdk::DspFormat format{};
    ExtensionDspParameters params;
    std::uint64_t epoch = 0;
    std::uint32_t frames = 0;
    Clock::time_point finished;
    unsigned strikes = 0;
    bool discontinuity = false, resetBeforeJob = false;

    void run() {
        sdk::DspFormat prepared{};
        std::uint64_t resetEpoch = 0;
        std::unique_lock lock(mutex);
        while (!revoked && fault == ExtensionDspFault::None) {
            changed.wait(lock, [&] { return revoked || fault != ExtensionDspFault::None || job == Job::Pending; });
            if (revoked || fault != ExtensionDspFault::None)
                break;
            job = Job::Running;
            lock.unlock();
            try {
                if (format.sampleRate != prepared.sampleRate || format.channels != prepared.channels ||
                    format.maxBlockFrames != prepared.maxBlockFrames) {
                    node->prepare(format);
                    prepared = format;
                    resetEpoch = 0;
                }
                if (resetBeforeJob || resetEpoch != epoch) {
                    node->reset();
                    resetEpoch = epoch;
                }
                node->processBlock({scratch.data(), frames, format.channels},
                                   {std::span(params.values).first(params.count), params.revision});
                const auto pcm = std::span(scratch).first(frames * format.channels);
                if (!std::all_of(pcm.begin(), pcm.end(), [](float sample) { return std::isfinite(sample); }))
                    setFault(ExtensionDspFault::NonFinite);
            } catch (...) {
                setFault(ExtensionDspFault::Exception);
            }
            lock.lock();
            finished = Clock::now();
            job = Job::Complete;
            changed.notify_one();
        }
        lock.unlock();
        node.reset();
    }

    void setFault(ExtensionDspFault error) noexcept {
        auto normal = ExtensionDspFault::None;
        fault.compare_exchange_strong(normal, error);
    }
};

ExtensionDspLane::ExtensionDspLane(std::unique_ptr<sdk::IDspNode> node)
    : m_state(std::make_shared<State>(std::move(node))) {
    // An in-process plugin that fails to return cannot be safely killed or
    // joined. The detached worker owns only its isolated node and buffers.
    std::thread([state = m_state] { state->run(); }).detach();
}
ExtensionDspLane::~ExtensionDspLane() { revoke(); }

void ExtensionDspLane::revoke() noexcept {
    {
        const std::lock_guard lock(m_state->mutex);
        m_state->revoked = true;
    }
    m_state->changed.notify_all();
}

bool ExtensionDspLane::available() const noexcept { return !m_state->revoked && fault() == ExtensionDspFault::None; }
ExtensionDspFault ExtensionDspLane::fault() const noexcept { return m_state->fault.load(); }

void ExtensionDspLane::process(std::span<float> block, sdk::DspFormat format, std::uint64_t epoch,
                               const ExtensionDspParameters &parameters) noexcept {
    if (!available() || block.empty() || !format.channels || block.size() % format.channels ||
        block.size() > m_state->scratch.size() || parameters.count > parameters.values.size())
        return;
    auto &state = *m_state;
    const auto budget = std::chrono::microseconds(std::clamp(64'000'000 / std::max(1, format.sampleRate), 300, 1400));
    const auto deadline = Clock::now() + budget;
    std::unique_lock lock(state.mutex);
    if (!available())
        return;
    if (state.job != State::Job::Pending && state.job != State::Job::Running) {
        std::copy(block.begin(), block.end(), state.scratch.begin());
        state.format = format;
        state.epoch = epoch;
        state.params = parameters;
        state.frames = std::uint32_t(block.size() / format.channels);
        state.resetBeforeJob = std::exchange(state.discontinuity, false);
        state.job = State::Job::Pending;
        state.changed.notify_one();
        if (state.changed.wait_until(lock, deadline, [&] { return state.job == State::Job::Complete || !available(); }) &&
            available() && state.finished <= deadline) {
            state.strikes = 0;
            std::copy_n(state.scratch.begin(), block.size(), block.begin());
            return;
        }
    }
    state.discontinuity = true;
    if (available() && ++state.strikes >= TimeoutLimit) {
        state.setFault(ExtensionDspFault::Timeout);
        state.changed.notify_all();
    }
}

void ExtensionDspSlot::bind(std::shared_ptr<ExtensionDspLane> lane, ExtensionDspParameters params,
                            bool clippingRisk) noexcept {
    if (m_lane != lane)
        reset();
    m_lane = std::move(lane);
    m_params = params;
    m_clippingRisk = clippingRisk;
}
void ExtensionDspSlot::prepare(int rate, std::size_t frames, std::size_t channels) {
    m_format = {rate, std::uint32_t(channels), std::uint32_t(frames)};
    reset();
}
void ExtensionDspSlot::processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept {
    if (isActive())
        m_lane->process(buffer.subspan(start * m_format.channels, frames * m_format.channels), m_format, m_epoch, m_params);
}

} // namespace nekotune::audio
