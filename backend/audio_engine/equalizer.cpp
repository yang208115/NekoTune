#include "audio_engine/equalizer.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace nekotune::audio {
namespace {
constexpr std::array<std::string_view, 6> TypeNames{"peaking", "low_shelf", "high_shelf", "low_pass", "high_pass", "notch"};

double angleAt(double frequency, double rate) noexcept { return 2 * std::numbers::pi * frequency / rate; }
} // namespace

std::string_view eqTypeName(EqType type) noexcept {
    const auto index = std::size_t(type);
    return index < TypeNames.size() ? TypeNames[index] : std::string_view{};
}

bool validEqBand(const EqBand &band) noexcept {
    const auto &filter = band.filter;
    return !eqTypeName(filter.type).empty() && filter.frequencyHz >= MinEqFrequency &&
           filter.frequencyHz <= MaxEqFrequency && filter.q >= MinEqQ && filter.q <= MaxEqQ &&
           filter.gainDb >= -12 && filter.gainDb <= 12;
}

double maxEqFrequency(double rate) noexcept {
    return std::min(MaxEqFrequency, rate * .499);
}

double eqHeadroomDb(std::span<const EqBand> bands) noexcept {
    double boost = 0;
    for (const auto &band : bands)
        if (band.enabled && hasGain(band.filter.type))
            boost = std::max(boost, band.filter.gainDb);
    return -boost;
}

std::array<EqBand, EqualizerFrequencies.size()> legacyEqBands(
    const std::array<double, EqualizerFrequencies.size()> &gains, double rate) noexcept {
    std::array<EqBand, EqualizerFrequencies.size()> bands{};
    const double bandwidthOctaves =
        std::log2(double(EqualizerFrequencies.back()) / double(EqualizerFrequencies.front())) /
        double(EqualizerFrequencies.size() - 1);
    for (std::size_t i = 0; i < bands.size(); ++i) {
        const double frequency = EqualizerFrequencies[i];
        auto &band = bands[i];
        band.enabled = 2 * frequency < rate;
        band.filter.frequencyHz = frequency;
        band.filter.gainDb = gains[i];
        if (band.enabled) {
            const double angle = angleAt(frequency, rate);
            const double sine = std::sin(angle);
            const double alpha = std::min(sine * std::sinh(std::numbers::ln2 / 2 * bandwidthOctaves * angle / sine), 1e8);
            band.filter.q = std::clamp(sine / (2 * alpha), MinEqQ, MaxEqQ);
        }
    }
    return bands;
}

std::array<double, EqualizerFrequencies.size()> migrateEqGains(
    std::span<const int> sourceFrequencies, std::span<const double> sourceGains) noexcept {
    std::array<double, EqualizerFrequencies.size()> result{};
    if (sourceFrequencies.empty() || sourceFrequencies.size() != sourceGains.size())
        return result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        const double f = double(EqualizerFrequencies[i]);
        if (f <= sourceFrequencies.front()) {
            result[i] = std::clamp(sourceGains.front(), -12.0, 12.0);
        } else if (f >= sourceFrequencies.back()) {
            result[i] = std::clamp(sourceGains.back(), -12.0, 12.0);
        } else {
            for (std::size_t j = 0; j + 1 < sourceFrequencies.size(); ++j) {
                const double low = sourceFrequencies[j];
                const double high = sourceFrequencies[j + 1];
                if (low <= f && f <= high) {
                    const double t = std::log(f / low) / std::log(high / low);
                    result[i] = std::clamp(std::lerp(sourceGains[j], sourceGains[j + 1], t), -12.0, 12.0);
                    break;
                }
            }
        }
    }
    return result;
}

std::array<double, EqualizerFrequencies.size()> migrateLegacyEqGains(
    const std::array<double, LegacyEqualizerFrequencies.size()> &legacyGains) noexcept {
    return migrateEqGains(LegacyEqualizerFrequencies, legacyGains);
}

// RBJ Audio EQ Cookbook. Shelf Q is the equivalent Q defined by the
// Cookbook's slope-to-Q relationship, so both shelf types use sin(w0)/(2Q).
BiquadCoefficients designBiquad(const EqFilter &filter, double rate) noexcept {
    if (rate <= 0 || filter.frequencyHz <= 0 || 2 * filter.frequencyHz >= rate ||
        (hasGain(filter.type) && filter.gainDb == 0))
        return IdentityBiquad;
    const double angle = angleAt(filter.frequencyHz, rate);
    const double cosine = std::cos(angle);
    const double alpha = std::min(1e8, std::sin(angle) / (2 * filter.q));
    const auto normalize = [](double b0, double b1, double b2, double a0, double a1, double a2) {
        return BiquadCoefficients{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
    };
    switch (filter.type) {
    case EqType::Peaking: {
        const double a = std::pow(10., filter.gainDb / 40);
        return normalize(1 + alpha * a, -2 * cosine, 1 - alpha * a,
                         1 + alpha / a, -2 * cosine, 1 - alpha / a);
    }
    case EqType::LowShelf:
    case EqType::HighShelf: {
        const double a = std::pow(10., filter.gainDb / 40);
        const double sum = a + 1, diff = a - 1;
        const double beta = 2 * std::sqrt(a) * alpha;
        if (filter.type == EqType::LowShelf)
            return normalize(a * (sum - diff * cosine + beta), 2 * a * (diff - sum * cosine),
                             a * (sum - diff * cosine - beta), sum + diff * cosine + beta,
                             -2 * (diff + sum * cosine), sum + diff * cosine - beta);
        return normalize(a * (sum + diff * cosine + beta), -2 * a * (diff + sum * cosine),
                         a * (sum + diff * cosine - beta), sum - diff * cosine + beta,
                         2 * (diff - sum * cosine), sum - diff * cosine - beta);
    }
    case EqType::LowPass: {
        const double sine = std::sin(angle / 2);
        const double b = sine * sine;
        return normalize(b, 2 * b, b, 1 + alpha, -2 * cosine, 1 - alpha);
    }
    case EqType::HighPass: {
        const double halfCosine = std::cos(angle / 2);
        const double b = halfCosine * halfCosine;
        return normalize(b, -2 * b, b, 1 + alpha, -2 * cosine, 1 - alpha);
    }
    case EqType::Notch:
        return normalize(1, -2 * cosine, 1, 1 + alpha, -2 * cosine, 1 - alpha);
    }
    return IdentityBiquad;
}

double biquadGainDb(const BiquadCoefficients &coefficients, double frequency, double rate) noexcept {
    const auto [b0, b1, b2, a1, a2] = coefficients;
    const auto z = std::polar(1., -angleAt(frequency, rate));
    const auto z2 = z * z;
    const double magnitude = std::abs((b0 + b1 * z + b2 * z2) / (1. + a1 * z + a2 * z2));
    return 20 * std::log10(std::max(1e-9, magnitude));
}

std::vector<double> equalizerResponse(std::span<const EqBand> bands, double preampDb, bool autoHeadroom,
                                      double rate, std::size_t points) {
    const double top = maxEqFrequency(rate);
    if (top <= MinEqFrequency || points < 2)
        return {};
    std::vector<BiquadCoefficients> coefficients;
    for (const auto &band : bands) {
        if (!band.enabled)
            continue;
        auto filter = band.filter;
        filter.frequencyHz = std::min(filter.frequencyHz, top);
        coefficients.push_back(designBiquad(filter, rate));
    }
    const double offset = preampDb + (autoHeadroom ? eqHeadroomDb(bands) : 0);
    std::vector<double> response(points, offset);
    for (std::size_t i = 0; i < points; ++i) {
        const double frequency = MinEqFrequency * std::pow(top / MinEqFrequency, double(i) / (points - 1));
        for (const auto &filter : coefficients)
            response[i] += biquadGainDb(filter, frequency, rate);
    }
    return response;
}
} // namespace nekotune::audio
