#pragma once

#include "audio_engine/extension_dsp.h"

#include <QList>
#include <QMap>
#include <QStringList>

namespace nekotune {

struct ExtensionDspParameter {
    QString id, name;
    float minimum, maximum, initial;
};
struct ExtensionDspDefinition {
    QString id, name;
    unsigned slot;
    QList<ExtensionDspParameter> parameters;
    bool clippingRisk;
    std::shared_ptr<audio::ExtensionDspLane> lane;
};
struct ExtensionDspPreference {
    bool enabled = false;
    QMap<QString, float> parameters;
    bool operator==(const ExtensionDspPreference &) const = default;
};
struct ExtensionDspSettings {
    QStringList order;
    QMap<QString, ExtensionDspPreference> nodes;
    bool operator==(const ExtensionDspSettings &) const = default;
};
struct ExtensionDspBinding {
    QString id, name;
    std::shared_ptr<audio::ExtensionDspLane> lane;
    audio::ExtensionDspParameters parameters;
    bool enabled = false, clippingRisk = false;
};
struct ExtensionDspProgram {
    std::array<ExtensionDspBinding, audio::MaxExtensionDspNodes> bindings;
    std::optional<std::array<unsigned, audio::MaxEffects>> order;
};

inline QString dspFaultKey(audio::ExtensionDspFault fault) {
    switch (fault) {
    case audio::ExtensionDspFault::Exception: return QStringLiteral("extension_dsp_exception");
    case audio::ExtensionDspFault::NonFinite: return QStringLiteral("extension_dsp_non_finite");
    case audio::ExtensionDspFault::Timeout: return QStringLiteral("extension_dsp_timeout");
    case audio::ExtensionDspFault::None: return {};
    }
    return {};
}

inline const std::array<QString, audio::BuiltinEffectOrder.size()> BuiltinDspIds{
    QStringLiteral("equalizer"), QStringLiteral("compressor"), QStringLiteral("crossfeed"),
    QStringLiteral("stereo_field"), QStringLiteral("channel_matrix"), QStringLiteral("convolution")};

} // namespace nekotune
