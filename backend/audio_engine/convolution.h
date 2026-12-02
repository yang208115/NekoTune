#pragma once

#include "audio_engine/dsp_chain.h"

#include <cstddef>
#include <memory>
#include <span>
#include <stop_token>

namespace nekotune::audio {

inline constexpr std::size_t MaxImpulseTaps = 65536;
inline constexpr std::size_t MaxImpulseFileBytes = 4 * 1024 * 1024;
inline constexpr int MaxImpulseSeconds = 2;

struct ImpulseFormat {
    int sampleRate = 0;
    unsigned channels = 0;
    std::size_t taps = 0;
};

struct PreparedImpulse;
ImpulseFormat impulseFormat(const PreparedImpulse &impulse) noexcept;
bool impulseClippingRisk(const PreparedImpulse &impulse) noexcept;

enum class ImpulseError { None, InvalidWave, UnsupportedWave, NonFinite, TooLong, UnsupportedRate, Cancelled };
struct ImpulsePreparation {
    std::shared_ptr<const PreparedImpulse> impulse;
    ImpulseError error = ImpulseError::None;
};

// Runs on a background thread. The returned spectra and coefficients are immutable.
ImpulsePreparation prepareImpulse(std::span<const std::byte> wav, int sampleRate, bool normalize, double trimDb,
                                  std::stop_token stop = {});

class Convolution final : public IDspModule {
  public:
    Convolution();
    ~Convolution() override;
    void prepare(int sampleRate, std::size_t maxBlockSize, std::size_t channels) override;
    void reset() noexcept override;
    void processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept override;
    bool isActive() const noexcept override;
    bool hasClippingRisk() const noexcept override;
    // The first partition is evaluated directly. Later partitions are ready
    // before their first output sample, so only delays encoded in the IR remain.
    std::size_t latencyFrames() const noexcept override { return 0; }
    std::size_t taps() const noexcept;
    std::size_t tailFrames() const noexcept;

    // The render thread borrows the impulse from the rack's read slot.
    void attach(const PreparedImpulse *impulse, float mix) noexcept;
    void setMix(float mix, std::size_t rampFrames) noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nekotune::audio
