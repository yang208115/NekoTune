#pragma once

#include "audio_engine/dsp_chain.h"
#include <nekotune/sdk/dsp_provider.h>

#include <array>
#include <atomic>

namespace nekotune::audio {

inline constexpr std::size_t MaxExtensionDspNodes = 7;
inline constexpr std::size_t MaxExtensionDspParameters = 16;
inline constexpr std::size_t ExtensionDspBlockFrames = 512;

enum class ExtensionDspFault { None, Exception, NonFinite, Timeout };

struct ExtensionDspParameters {
    std::array<float, MaxExtensionDspParameters> values{};
    std::size_t count = 0;
    std::uint64_t revision = 0;
};

// Isolated execution lane. Only the PCM producer may submit blocks. The
// device callback never waits for extension code or holds a lane reference.
class ExtensionDspLane final {
  public:
    explicit ExtensionDspLane(std::unique_ptr<sdk::IDspNode> node);
    ~ExtensionDspLane();
    void revoke() noexcept;
    bool available() const noexcept;
    ExtensionDspFault fault() const noexcept;
    void process(std::span<float> block, sdk::DspFormat format, std::uint64_t epoch,
                 const ExtensionDspParameters &parameters) noexcept;

  private:
    struct State;
    std::shared_ptr<State> m_state;
};

class ExtensionDspSlot final : public IDspModule {
  public:
    void bind(std::shared_ptr<ExtensionDspLane> lane, ExtensionDspParameters params, bool clippingRisk) noexcept;
    void prepare(int rate, std::size_t frames, std::size_t channels) override;
    void reset() noexcept override { ++m_epoch; }
    void processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept override;
    bool isActive() const noexcept override { return m_lane && m_lane->available(); }
    bool isAvailable() const noexcept override { return m_format.channels == 2; }
    bool hasClippingRisk() const noexcept override { return isActive() && m_clippingRisk; }
    std::size_t latencyFrames() const noexcept override { return 0; }

  private:
    std::shared_ptr<ExtensionDspLane> m_lane;
    ExtensionDspParameters m_params;
    sdk::DspFormat m_format{};
    std::uint64_t m_epoch = 0;
    bool m_clippingRisk = false;
};

} // namespace nekotune::audio
