#pragma once

#include <array>
#include <cmath>

namespace nekotune::audio {

using BiquadCoefficients = std::array<double, 5>; // b0, b1, b2, a1, a2

struct BiquadState {
    double z1 = 0;
    double z2 = 0;

    double process(double input, const BiquadCoefficients &coefficients) noexcept {
        const auto [b0, b1, b2, a1, a2] = coefficients;
        const double output = b0 * input + z1;
        z1 = b1 * input - a1 * output + z2;
        z2 = b2 * input - a2 * output;
        // Flush inaudible IIR tails before they reach denormal values.
        if (std::abs(z1) < 1e-24)
            z1 = 0;
        if (std::abs(z2) < 1e-24)
            z2 = 0;
        return output;
    }
};

} // namespace nekotune::audio
