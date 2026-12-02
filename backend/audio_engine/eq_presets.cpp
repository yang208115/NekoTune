#include "audio_engine/eq_presets.h"

#include <algorithm>
#include <cmath>

namespace nekotune::audio {
namespace {

std::array<double, EqualizerFrequencies.size()> fromLegacy10(
    const std::array<double, LegacyEqualizerFrequencies.size()> &legacy) noexcept {
    auto migrated = migrateLegacyEqGains(legacy);
    for (double &gain : migrated) {
        gain = std::round(gain * 10.0) / 10.0;
        if (gain == 0.0)
            gain = 0.0;
    }
    return migrated;
}

} // namespace

std::string_view builtinEqCategoryName(BuiltinEqCategory category) noexcept {
    switch (category) {
    case BuiltinEqCategory::Style:
        return "style";
    case BuiltinEqCategory::Target:
        return "target";
    case BuiltinEqCategory::Utility:
        return "utility";
    }
    return {};
}

std::span<const BuiltinGraphicEqPreset> builtinGraphicEqPresets() noexcept {
    static const std::array<BuiltinGraphicEqPreset, 24> presets{{
        // Style presets
        {"flat", BuiltinEqCategory::Style, {}},
        {"bass", BuiltinEqCategory::Style,
         {6, 6, 6, 5.5, 5.5, 5, 4.5, 4.5, 4, 3.5, 2.5, 2, 1.5, 0.5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {"vocal", BuiltinEqCategory::Style,
         {-2, -2, -2, -2, -2, -2, -1.5, -1.5, -1, -0.5, -0.5, 0, 0.5, 1.5, 2, 2.5, 2.5, 3, 3, 3, 3, 2.5, 2.5, 2, 1.5, 0.5, 0, -0.5, -0.5, -1, -1}},
        {"bright", BuiltinEqCategory::Style,
         {0, 0, 0, 0, 0, 0, 0, 0, 0, -0.5, -0.5, -1, -1, -1, -1, -0.5, -0.5, 0, 0.5, 0.5, 1, 1.5, 2.5, 3, 3.5, 3.5, 4, 4, 4, 4, 4}},
        {"loudness", BuiltinEqCategory::Style, fromLegacy10({4.0, 3.5, 2.0, 0.5, -0.5, -0.5, 0.3, 1.5, 2.2, 2.4})},
        {"night", BuiltinEqCategory::Style, fromLegacy10({-2.0, -2.0, -1.5, -0.5, 0.0, 1.0, 0.8, -0.5, -2.0, -3.0})},
        {"warm", BuiltinEqCategory::Style, fromLegacy10({1.5, 2.0, 2.0, 1.2, 0.4, 0.0, -0.4, -0.8, -1.0, -1.2})},
        {"anime", BuiltinEqCategory::Style, fromLegacy10({1.5, 1.2, 0.6, -0.5, -0.8, 0.8, 2.0, 2.6, 2.2, 1.0})},
        {"rock", BuiltinEqCategory::Style, fromLegacy10({2.5, 2.0, 1.0, -0.5, -1.0, 0.0, 1.2, 2.3, 2.0, 1.2})},
        {"classical", BuiltinEqCategory::Style, fromLegacy10({0.5, 0.5, 0.0, 0.0, -0.3, -0.2, 0.4, 1.0, 1.2, 0.8})},

        // Reference / AutoEq target curves
        {"harman_2018", BuiltinEqCategory::Target,
         {2.3, 2.5, 2.6, 2.6, 2.4, 2.1, 1.8, 1.4, 1, 0.6, 0.3, 0.1, 0, 0, 0, 0, 0.1, 0.3, 0.6, 0.9, 1.2, 1.5, 1.7, 1.8, 1.7, 1.5, 1.2, 0.9, 0.6, 0.3, 0.1}},
        {"harman_ie_2019", BuiltinEqCategory::Target,
         {2.6, 2.8, 3, 2.9, 2.7, 2.4, 2, 1.5, 1, 0.5, 0.2, 0, -0.1, -0.1, 0, 0.2, 0.5, 0.9, 1.2, 1.5, 1.7, 1.8, 1.7, 1.5, 1.3, 1.1, 0.9, 0.6, 0.4, 0.2, 0}},
        {"diffuse_field", BuiltinEqCategory::Target,
         {-1.6, -1.5, -1.4, -1.2, -1, -0.8, -0.5, -0.2, 0, 0.3, 0.6, 0.9, 1.2, 1.5, 1.8, 2.1, 2.4, 2.6, 2.7, 2.6, 2.4, 2.1, 1.7, 1.3, 0.9, 0.5, 0.2, 0, -0.2, -0.4, -0.6}},
        {"bk_room", BuiltinEqCategory::Target,
         {2, 1.9, 1.8, 1.7, 1.5, 1.3, 1.1, 0.9, 0.6, 0.4, 0.2, 0, -0.2, -0.4, -0.6, -0.8, -1, -1.1, -1.2, -1.3, -1.4, -1.5, -1.6, -1.7, -1.8, -1.8, -1.9, -1.9, -2, -2, -2}},
        {"harman_oe_2013", BuiltinEqCategory::Target,
         {1.5, 1.3, 1.3, 1.4, 1.3, 1, 0.2, -0.4, -1.2, -1.9, -2.4, -2.4, -2, -1.5, -1.2, -0.8, -0.3, 0, 0.8, 2.7, 5.4, 8.1, 9.1, 7.5, 5.4, 3.3, 0.9, -2.1, -6.3, -11.5, -12}},
        {"harman_oe_2015", BuiltinEqCategory::Target,
         {3.3, 3.2, 3.3, 3.4, 3.2, 2.7, 1.7, 0.6, -0.7, -1.7, -2.4, -2.4, -1.9, -1.4, -1.2, -0.9, -0.4, 0, 0.8, 2.6, 5.2, 8.6, 10, 8.7, 6.7, 5, 2.5, -0.7, -4.9, -10.4, -12}},
        {"harman_oe_2018_no_bass", BuiltinEqCategory::Target,
         {-2.1, -2, -2, -2.2, -2.4, -2.5, -2.5, -2.2, -2.1, -2.1, -2.4, -2.2, -1.6, -1.2, -0.9, -0.5, -0.2, 0, 0.8, 2.7, 5.3, 7.4, 8.5, 8.2, 6.4, 4.7, 2.4, -0.7, -5, -9.2, -12}},
        {"harman_ie_2016", BuiltinEqCategory::Target,
         {6.9, 7.1, 7.3, 7.3, 7.3, 6.7, 5.8, 4.3, 2.1, -0.2, -1.4, -2, -2, -1.6, -1.3, -0.9, -0.4, 0, 0.7, 2.6, 5.3, 8, 9, 7.4, 5.3, 3.2, 0.8, -2.2, -6.4, -11.6, -12}},
        {"harman_ie_2017", BuiltinEqCategory::Target,
         {7.9, 8, 7.9, 7.6, 6.7, 5.6, 4.2, 3, 1.6, 0.2, -1, -1.7, -1.6, -1.4, -1.3, -1, -0.4, 0, 1, 3.1, 5.8, 9.1, 10.3, 9.1, 7.7, 7.2, 6.5, -3.4, -4.9, -12, -12}},
        {"harman_ie_2019_no_bass", BuiltinEqCategory::Target,
         {-1.4, -1.2, -1.2, -1.4, -1.9, -2.3, -2.4, -2.1, -1.6, -1.4, -1.7, -1.9, -1.8, -1.6, -1.4, -1.1, -0.6, 0, 1.1, 3.1, 5.8, 8.3, 9.4, 8.9, 7.7, 6.4, 3.6, -0.8, -5.4, -10.2, -12}},
        {"harman_speaker_room_2013", BuiltinEqCategory::Target,
         {-4, -4.1, -4.2, -4, -4.1, -4.2, -4.3, -3.8, -3.7, -3.4, -3.5, -3.3, -2.7, -2.1, -1.8, -1.4, -0.7, 0, 0.9, 3.3, 6.1, 9.5, 11, 9.5, 7.6, 6.3, 3.8, 1.2, -3.2, -8.2, -12}},
        {"diffuse_field_iso", BuiltinEqCategory::Target,
         {-4.1, -4.1, -4.1, -4.1, -4.1, -4.1, -4.1, -4.1, -3.9, -3.7, -3.5, -3.3, -3, -2.6, -2, -1.3, -0.8, 0, 1.4, 3.6, 6.9, 11.2, 11.6, 8.8, 6.5, 5.3, 5.4, 2.7, -0.3, -3.4, -6.9}},
        {"diffuse_field_kemar", BuiltinEqCategory::Target,
         {-3.8, -3.8, -3.8, -3.8, -3.8, -3.8, -3.8, -3.8, -3.9, -4, -3.8, -3.6, -3.3, -2.7, -1.8, -1, -0.3, 0, 1.3, 3.9, 7.9, 11.1, 11.1, 9.4, 6.9, 5.1, 5.4, 3.2, 1.4, -2.7, -5.2}},
        {"diffuse_field_5128", BuiltinEqCategory::Target,
         {-4.2, -4.2, -4.2, -4.2, -4.1, -4, -4, -3.9, -3.8, -3.7, -3.5, -3.2, -2.9, -2.4, -1.8, -0.9, 0, 0, 1.6, 3.4, 5.9, 10, 12, 10.1, 9.1, 7.6, 8.4, 4.4, 1.2, -0.1, -5.3}},
    }};
    return presets;
}

const BuiltinGraphicEqPreset *findBuiltinGraphicEqPreset(std::string_view id) noexcept {
    const auto presets = builtinGraphicEqPresets();
    const auto it = std::find_if(presets.begin(), presets.end(),
                                 [id](const BuiltinGraphicEqPreset &preset) { return preset.id == id; });
    return it == presets.end() ? nullptr : &*it;
}

const std::vector<BuiltinParametricEqPreset> &builtinParametricEqPresets() {
    static const std::vector<BuiltinParametricEqPreset> presets{
        {"sub_cleanup", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::HighPass, 28, 0.7, 0}, true},
            {{EqType::LowShelf, 70, 0.8, 1.5}, true},
            {{EqType::Peaking, 240, 1.1, -2.5}, true},
        }},
        {"vocal_de_ess", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::Peaking, 180, 1.0, -1.5}, true},
            {{EqType::Peaking, 3200, 0.9, 1.5}, true},
            {{EqType::Peaking, 7200, 4.2, -4.5}, true},
            {{EqType::LowPass, 18000, 0.7, 0}, true},
        }},
        {"headphone_notch", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::LowShelf, 35, 0.8, 1.5}, true},
            {{EqType::Peaking, 2800, 1.4, -2.0}, true},
            {{EqType::Notch, 6200, 7.5, 0}, true},
            {{EqType::Peaking, 9000, 2.2, -2.5}, true},
        }},
        {"subsonic_filter", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::HighPass, 24, 0.7, 0}, true},
            {{EqType::LowShelf, 80, 0.7, 0.8}, true},
        }},
        {"sibilance_tamer", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::Peaking, 180, 1.0, -1.2}, true},
            {{EqType::Peaking, 5600, 3.5, -2.8}, true},
            {{EqType::Notch, 8200, 6.0, 0}, true},
            {{EqType::HighShelf, 12500, 0.8, -1.0}, true},
        }},
        {"bluetooth_cleanup", BuiltinEqCategory::Utility, 0.0, {
            {{EqType::HighPass, 55, 0.7, 0}, true},
            {{EqType::LowShelf, 120, 0.8, -2.0}, true},
            {{EqType::Peaking, 420, 1.2, -2.0}, true},
            {{EqType::HighShelf, 8500, 0.8, 2.0}, true},
            {{EqType::LowPass, 18000, 0.7, 0}, true},
        }},
    };
    return presets;
}

const BuiltinParametricEqPreset *findBuiltinParametricEqPreset(std::string_view id) {
    const auto &presets = builtinParametricEqPresets();
    const auto it = std::find_if(presets.begin(), presets.end(),
                                 [id](const BuiltinParametricEqPreset &preset) { return preset.id == id; });
    return it == presets.end() ? nullptr : &*it;
}

} // namespace nekotune::audio
