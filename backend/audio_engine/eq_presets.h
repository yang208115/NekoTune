#pragma once

#include "audio_engine/equalizer.h"

#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace nekotune::audio {

enum class BuiltinEqCategory { Style, Target, Utility };

struct BuiltinGraphicEqPreset {
    std::string_view id;
    BuiltinEqCategory category;
    std::array<double, EqualizerFrequencies.size()> gains;
};

struct BuiltinParametricEqPreset {
    std::string_view id;
    BuiltinEqCategory category;
    double preampDb;
    std::vector<EqBand> bands;
};

std::string_view builtinEqCategoryName(BuiltinEqCategory category) noexcept;
std::span<const BuiltinGraphicEqPreset> builtinGraphicEqPresets() noexcept;
const BuiltinGraphicEqPreset *findBuiltinGraphicEqPreset(std::string_view id) noexcept;
const std::vector<BuiltinParametricEqPreset> &builtinParametricEqPresets();
const BuiltinParametricEqPreset *findBuiltinParametricEqPreset(std::string_view id);

} // namespace nekotune::audio
