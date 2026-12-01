#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace nekotune::audio {

class TruePeakDetector {
  public:
    static constexpr std::size_t Taps = 12;
    void prepare(std::size_t channels);
    void reset() noexcept;
    float push(std::span<const float> frame) noexcept;

  private:
    using History = std::array<float, Taps * 2>;
    std::vector<History> m_history;
    std::size_t m_write = 0;
};

} // namespace nekotune::audio
