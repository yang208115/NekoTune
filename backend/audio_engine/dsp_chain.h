#pragma once

#include "audio_engine/effect_settings.h"
#include "audio_engine/equalizer.h"
#include "audio_engine/signal_telemetry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace nekotune::audio {

class IDspModule {
  public:
    virtual ~IDspModule() = default;
    // Allocate audio buffers here. Modules on the device thread must never
    // allocate or wait.
    virtual void prepare(int sampleRate, std::size_t maxBlockSize, std::size_t channels) = 0;
    virtual void reset() noexcept = 0;
    // Interleaved PCM. Both offsets and lengths count frames per channel.
    virtual void processBlock(std::span<float> buffer, std::size_t startSample,
                              std::size_t numSamples) noexcept = 0;
    virtual bool isActive() const noexcept = 0;
    virtual bool isAvailable() const noexcept { return isActive(); }
    virtual bool hasClippingRisk() const noexcept = 0;
    virtual std::size_t latencyFrames() const noexcept = 0;
};

inline constexpr std::size_t MaxEffects = 13;
inline constexpr std::uint32_t EqualizerEffect = effectBit(RackEffect::Equalizer);

struct PreparedImpulse;
struct RackConvolution {
    std::shared_ptr<const PreparedImpulse> impulse;
    bool enabled = false;
    float mix = 1;
};

struct RackSettings {
    // Slot 0 is the EQ, slots 1–7 are external, and slots 8–12 are built-ins.
    std::array<unsigned, MaxEffects> order{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    std::uint32_t enabledEffects = 0;
    EffectSettings effects;
    RackConvolution convolution;
    bool limiterEnabled = false;
    bool meterEnabled = false;
    bool autoHeadroom = true;
    double preampDb = 0;
    std::array<double, EqualizerFrequencies.size()> gainsDb{};
    // An engaged span selects the parametric bank, even when empty.
    std::optional<std::span<const EqBand>> parametricBands;
    std::optional<std::uint64_t> activeRoute(std::uint32_t available = ~0u) const noexcept;
};

class DspChain final : public IDspModule {
  public:
    // Effects remain owned by the caller and must outlive the chain. Their
    // latency and active status are fixed between prepare calls.
    explicit DspChain(std::span<IDspModule *const> effects = {});
    ~DspChain() override;

    // Preparation/reset have exclusive access. The first render adopts its
    // configuration immediately. While running, publish from one control
    // thread and query/process from one render thread.
    void prepare(int sampleRate, std::size_t maxBlockSize, std::size_t channels) override;
    void reset() noexcept override;
    bool publish(const RackSettings &settings) noexcept;
    void processBlock(std::span<float> buffer, std::size_t startSample,
                      std::size_t numSamples) noexcept override;
    void processBlock(std::span<float> buffer, std::size_t startSample,
                      std::size_t numSamples, DspObservation *observation) noexcept;
    // Control-thread snapshot of the last accepted configuration.
    RackStatus configuredRack() const noexcept;
    bool isActive() const noexcept override;
    bool hasClippingRisk() const noexcept override;
    // Latency of the wet path installed by the render thread.
    std::size_t latencyFrames() const noexcept override;
    // Fixed limiter delay after prepare, including before the first render.
    std::size_t lookaheadLatencyFrames() const noexcept;
    // Additional render-thread tail beyond the fixed lookahead delay.
    std::size_t convolutionTailFrames() const noexcept;

    // Most recent block's peak, read from any thread. Metering leaves PCM intact.
    float peakLevel() const noexcept;
    float rmsLevel() const noexcept;
    // Peak linked compression in the most recent block, before makeup and parallel mixing.
    float gainReductionDb() const noexcept;
    // Cumulative coefficient designs on the render thread, useful for profiling.
    std::uint64_t eqCoefficientDesigns() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nekotune::audio
