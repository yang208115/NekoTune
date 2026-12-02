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

inline constexpr std::array<int, 31> EqualizerFrequencies{
    20, 25, 31, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
    800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};
inline constexpr std::array<int, 10> LegacyEqualizerFrequencies{
    31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
inline constexpr std::array<int, 24> Legacy24EqualizerFrequencies{
    20, 27, 36, 50, 67, 90, 120, 160, 220, 300, 400, 550,
    750, 1000, 1350, 1800, 2400, 3300, 4500, 6000, 8000, 11000, 15000, 20000};
inline constexpr std::size_t MaxEqBands = 31;
static_assert(EqualizerFrequencies.size() <= MaxEqBands);
static_assert(MaxEqBands <= 64);
inline constexpr double MinEqFrequency = 20, MaxEqFrequency = 20000, MinEqQ = .05, MaxEqQ = 30;
inline constexpr BiquadCoefficients IdentityBiquad{1, 0, 0, 0, 0};

constexpr bool hasGain(EqType type) noexcept { return type <= EqType::HighShelf; }
std::string_view eqTypeName(EqType type) noexcept;
bool validEqBand(const EqBand &band) noexcept;
double maxEqFrequency(double rate) noexcept;
double eqHeadroomDb(std::span<const EqBand> bands) noexcept;
// Preserve the graphic EQ's constant-octave bandwidth using its equivalent Q at this rate.
std::array<EqBand, EqualizerFrequencies.size()> legacyEqBands(
    const std::array<double, EqualizerFrequencies.size()> &gains, double rate) noexcept;
std::array<double, EqualizerFrequencies.size()> migrateEqGains(
    std::span<const int> sourceFrequencies, std::span<const double> sourceGains) noexcept;
std::array<double, EqualizerFrequencies.size()> migrateLegacyEqGains(
    const std::array<double, LegacyEqualizerFrequencies.size()> &legacyGains) noexcept;
BiquadCoefficients designBiquad(const EqFilter &filter, double rate) noexcept;
double biquadGainDb(const BiquadCoefficients &coefficients, double frequency, double rate) noexcept;
std::vector<double> equalizerResponse(std::span<const EqBand> bands, double preampDb, bool autoHeadroom,
                                      double rate, std::size_t points);

} // namespace nekotune::audio
