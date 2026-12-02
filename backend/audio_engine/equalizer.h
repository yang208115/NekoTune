#pragma once

#include "audio_engine/biquad.h"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace nekotune::audio {

enum class EqType : std::uint64_t { Peaking, LowShelf, HighShelf, LowPass, HighPass, Notch };

struct EqFilter {
    EqType type = EqType::Peaking;
    double frequencyHz = 1000;
    double q = .7071067811865476;
    double gainDb = 0;
    bool operator==(const EqFilter &) const = default;
};

struct EqBand {
    EqFilter filter;
    bool enabled = true;
    bool operator==(const EqBand &) const = default;
};

inline constexpr std::array<int, 10> EqualizerFrequencies{31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
inline constexpr std::size_t MaxEqBands = 24;
inline constexpr double MinEqFrequency = 20, MaxEqFrequency = 20000, MinEqQ = .05, MaxEqQ = 30;
inline constexpr BiquadCoefficients IdentityBiquad{1, 0, 0, 0, 0};

constexpr bool hasGain(EqType type) noexcept { return type <= EqType::HighShelf; }
std::string_view eqTypeName(EqType type) noexcept;
bool validEqBand(const EqBand &band) noexcept;
double maxEqFrequency(double rate) noexcept;
double eqHeadroomDb(std::span<const EqBand> bands) noexcept;
// Preserve the original octave bandwidth using its equivalent Q at this rate.
std::array<EqBand, EqualizerFrequencies.size()> legacyEqBands(
    const std::array<double, EqualizerFrequencies.size()> &gains, double rate) noexcept;
BiquadCoefficients designBiquad(const EqFilter &filter, double rate) noexcept;
double biquadGainDb(const BiquadCoefficients &coefficients, double frequency, double rate) noexcept;
std::vector<double> equalizerResponse(std::span<const EqBand> bands, double preampDb, bool autoHeadroom,
                                      double rate, std::size_t points);

} // namespace nekotune::audio
