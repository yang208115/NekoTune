#pragma once

#include <array>
#include <cstdint>

namespace nekotune::audio {

// Slots 1–7 are reserved for caller-supplied effects.
enum class RackEffect : unsigned { Equalizer = 0, Compressor = 8, Crossfeed, StereoField, ChannelMatrix, Convolution };
inline constexpr std::array BuiltinEffectOrder{RackEffect::Equalizer, RackEffect::Compressor, RackEffect::Crossfeed,
                                               RackEffect::StereoField, RackEffect::ChannelMatrix, RackEffect::Convolution};

constexpr std::uint32_t effectBit(RackEffect effect) noexcept {
    return 1u << static_cast<unsigned>(effect);
}

struct CompressorSettings {
    bool enabled = false;
    double thresholdDb = -18, ratio = 3, attackMs = 10, releaseMs = 100, kneeDb = 6, makeupDb = 0, mix = 1;
    bool operator==(const CompressorSettings &) const = default;
};

struct CrossfeedSettings {
    bool enabled = false;
    double amount = .3, cutoffHz = 700;
    bool operator==(const CrossfeedSettings &) const = default;
};

struct StereoFieldSettings {
    bool enabled = false;
    double width = 1, midDb = 0, sideDb = 0;
    bool operator==(const StereoFieldSettings &) const = default;
};

struct ChannelMatrixSettings {
    bool enabled = false;
    bool mono = false, swap = false, muteLeft = false, muteRight = false, invertLeft = false, invertRight = false;
    bool operator==(const ChannelMatrixSettings &) const = default;
};

struct EffectSettings {
    CompressorSettings compressor;
    CrossfeedSettings crossfeed;
    StereoFieldSettings stereoField;
    ChannelMatrixSettings channelMatrix;
    bool operator==(const EffectSettings &) const = default;
};

struct EffectsRackSettings {
    std::array<RackEffect, BuiltinEffectOrder.size()> order = BuiltinEffectOrder;
    EffectSettings effects;
    bool operator==(const EffectsRackSettings &) const = default;
};

bool validEffects(const EffectSettings &settings) noexcept;
bool validEffectOrder(const std::array<RackEffect, BuiltinEffectOrder.size()> &order) noexcept;

} // namespace nekotune::audio
