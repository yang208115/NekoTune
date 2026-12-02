#include "ipc/serialization/audio_serialization.h"
#include "audio/eq_json.h"
#include <QJsonArray>
#include <QSet>
#include <cmath>
#include <limits>
#include <type_traits>
namespace nekotune {
namespace {
QJsonObject presetJson(const audio::EqPreset &preset) {
    return {{"preamp_db", preset.preampDb}, {"bands", eqBandsJson(preset.bands)}};
}
std::optional<audio::EqPreset> parsePreset(const QJsonObject &json) {
    auto bands = parseEqBands(json.value("bands"));
    if (!bands || !json.value("preamp_db").isDouble())
        return {};
    return audio::EqPreset{json.value("preamp_db").toDouble(), std::move(*bands)};
}
// The order is the persisted permutation of stable IDs, independent of the
// implementation's slot numbers.
constexpr std::array EffectIds{"equalizer", "compressor", "crossfeed", "stereo_field", "channel_matrix", "convolution"};

QString effectId(unsigned slot) {
    const auto found = std::find(audio::BuiltinEffectOrder.begin(), audio::BuiltinEffectOrder.end(),
                                 static_cast<audio::RackEffect>(slot));
    if (found != audio::BuiltinEffectOrder.end())
        return QString::fromLatin1(EffectIds[std::size_t(found - audio::BuiltinEffectOrder.begin())]);
    return QStringLiteral("effect_%1").arg(slot);
}

QJsonObject rackStatusJson(const audio::RackStatus &rack, const QMap<unsigned, ExtensionDspPathNode> &extensions = {}) {
    QJsonArray order;
    QJsonObject modules;
    for (const auto id : EffectIds)
        modules.insert(id, QJsonObject{{"active", false}, {"clippingRisk", false}});
    for (auto route = rack.route; route; route >>= 4) {
        const unsigned slot = unsigned(route & 15) - 1;
        const auto extension = extensions.constFind(slot);
        const bool externalSlot = slot > 0 && slot < static_cast<unsigned>(audio::RackEffect::Compressor);
        if (externalSlot && (extension == extensions.end() || !extension->error.isEmpty()))
            continue;
        const auto id = externalSlot ? extension->id : effectId(slot);
        order.append(id);
        QJsonObject status{{"active", true}, {"clippingRisk", bool(rack.clippingRiskMask & (1u << slot))}};
        if (slot == static_cast<unsigned>(audio::RackEffect::Convolution)) {
            status.insert("taps", qint64(rack.convolutionTaps));
            status.insert("latency_frames", qint64(rack.convolutionLatencyFrames));
        }
        modules.insert(id, status);
    }
    for (const auto &node : extensions) {
        auto status = modules.contains(node.id) ? modules.value(node.id).toObject() :
                      QJsonObject{{"active", false}, {"clippingRisk", false}};
        status.insert("name", node.name);
        status.insert("error", node.error);
        modules.insert(node.id, status);
    }
    return {{"order", order}, {"modules", modules}, {"clippingRisk", rack.clippingRiskMask != 0},
            {"headroom", QJsonObject{{"active", rack.headroomGain < 1}, {"clippingRisk", false},
                                     {"gain_db", 20 * std::log10(rack.headroomGain)}}},
            {"limiter", QJsonObject{{"active", rack.limiterActive}, {"clippingRisk", false}}}};
}

template <class Settings, class Visitor>
void effectFields(Settings &settings, Visitor visit) {
    visit("enabled", settings.enabled);
    using T = std::remove_cv_t<Settings>;
    if constexpr (std::is_same_v<T, audio::CompressorSettings>) {
        visit("threshold_db", settings.thresholdDb);
        visit("ratio", settings.ratio);
        visit("attack_ms", settings.attackMs);
        visit("release_ms", settings.releaseMs);
        visit("knee_db", settings.kneeDb);
        visit("makeup_db", settings.makeupDb);
        visit("mix", settings.mix);
    } else if constexpr (std::is_same_v<T, audio::CrossfeedSettings>) {
        visit("amount", settings.amount);
        visit("cutoff_hz", settings.cutoffHz);
    } else if constexpr (std::is_same_v<T, audio::StereoFieldSettings>) {
        visit("width", settings.width);
        visit("mid_db", settings.midDb);
        visit("side_db", settings.sideDb);
    } else if constexpr (std::is_same_v<T, audio::ChannelMatrixSettings>) {
        visit("mono", settings.mono);
        visit("swap", settings.swap);
        visit("mute_l", settings.muteLeft);
        visit("mute_r", settings.muteRight);
        visit("invert_l", settings.invertLeft);
        visit("invert_r", settings.invertRight);
    }
}

template <class Settings> QJsonObject effectJson(const Settings &settings) {
    QJsonObject json;
    effectFields(settings, [&json](const char *key, auto value) { json.insert(key, value); });
    return json;
}

template <class Settings>
bool readEffect(const QJsonObject &rack, const char *id, Settings &settings) {
    const auto value = rack.value(id);
    if (value.isUndefined())
        return true;
    if (!value.isObject())
        return false;
    const auto json = value.toObject();
    bool valid = true;
    qsizetype matched = 0;
    effectFields(settings, [&json, &valid, &matched](const char *key, auto &field) {
        const auto entry = json.value(key);
        if (entry.isUndefined())
            return;
        ++matched;
        if constexpr (std::is_same_v<std::remove_reference_t<decltype(field)>, bool>) {
            valid &= entry.isBool();
            field = entry.toBool();
        } else {
            valid &= entry.isDouble();
            field = entry.toDouble();
        }
    });
    return valid && matched == json.size();
}

QJsonObject effectsJson(const audio::EffectsRackSettings &rack) {
    QJsonArray order;
    for (const auto effect : rack.order) {
        const auto found = std::find(audio::BuiltinEffectOrder.begin(), audio::BuiltinEffectOrder.end(), effect);
        if (found != audio::BuiltinEffectOrder.end())
            order.append(EffectIds[std::size_t(found - audio::BuiltinEffectOrder.begin())]);
    }
    return {{"order", order},
            {"compressor", effectJson(rack.effects.compressor)}, {"crossfeed", effectJson(rack.effects.crossfeed)},
            {"stereo_field", effectJson(rack.effects.stereoField)}, {"channel_matrix", effectJson(rack.effects.channelMatrix)}};
}

bool readEffects(const QJsonValue &value, audio::EffectsRackSettings &rack) {
    if (!value.isObject())
        return false;
    const auto json = value.toObject();
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (it.key() != "order" && std::none_of(EffectIds.begin() + 1, EffectIds.end() - 1, [&it](const char *id) {
                return it.key() == id;
            }))
            return false;
    }
    if (json.contains("order")) {
        const auto order = json.value("order").toArray();
        const auto currentSize = qsizetype(rack.order.size());
        // Preserve the order saved by versions with only five effects.
        if (order.size() != currentSize && order.size() != currentSize - 1)
            return false;
        rack.order.back() = audio::RackEffect::Convolution;
        for (qsizetype i = 0; i < order.size(); ++i) {
            const auto id = order[i].toString();
            const auto found = std::find_if(EffectIds.begin(), EffectIds.end(), [&id](const char *key) {
                return id == key;
            });
            if (found == EffectIds.end())
                return false;
            rack.order[i] = audio::BuiltinEffectOrder[std::size_t(found - EffectIds.begin())];
        }
    }
    return readEffect(json, "compressor", rack.effects.compressor) && readEffect(json, "crossfeed", rack.effects.crossfeed) &&
           readEffect(json, "stereo_field", rack.effects.stereoField) && readEffect(json, "channel_matrix", rack.effects.channelMatrix);
}
} // namespace

QJsonObject audioSignalPathJson(const AudioSignalPath &path) {
    QJsonArray routes;
    for (const auto &route : path.routes) {
        const auto &format = route.decoded;
        routes.append(QJsonObject{{"role", route.role},
                                  {"decode", QJsonObject{{"format", format.codec}, {"sample_rate", format.sampleRate},
                                                         {"channels", format.channels}, {"bit_depth", format.bitDepth}}},
                                  {"replay_gain", QJsonObject{{"mode", path.replayGainMode}, {"gain_db", route.replayGain.gainDb},
                                                              {"source", route.replayGain.source},
                                                              {"peak_limited", route.replayGain.peakLimited}}}});
    }
    QJsonArray reasons;
    for (const auto &reason : path.bitPerfectReasons())
        reasons.append(reason);
    return {{"supported", path.supported}, {"routes", routes}, {"mixing", path.mixing},
            {"resampler_bypassed", path.resamplerBypassed}, {"dspActive", path.dspActive()},
            {"rack", rackStatusJson(path.rack, path.extensionDsp)}, {"limiter_lookahead_frames", path.limiterLookaheadFrames},
            {"output", QJsonObject{{"device", path.device}, {"driver", path.driver}, {"mode", path.outputMode},
                                   {"sample_rate", path.outputSampleRate}, {"callback_sample_rate", path.callbackSampleRate},
                                   {"volume", path.volume}}},
            {"bit_perfect_candidate", reasons.isEmpty()}, {"bit_perfect_reasons", reasons}};
}

QJsonObject audioTelemetryJson(const std::optional<audio::SignalTelemetry> &telemetry,
                               const AudioSignalPath &path) {
    if (!telemetry)
        return {{"available", false}};
    const auto &dsp = telemetry->dsp;
    const auto &activeRack = dsp.rackRevision == path.rackRevision ? dsp.rack : path.rack;
    auto rack = rackStatusJson(activeRack, path.extensionDsp);
    auto modules = rack.value("modules").toObject();
    auto compressor = modules.value("compressor").toObject();
    compressor.insert("gainReductionDb", dsp.compressorGainReductionDb);
    modules.insert("compressor", compressor);
    rack.insert("modules", modules);
    auto headroom = rack.value("headroom").toObject();
    headroom.insert("engaged", dsp.headroomEngaged);
    rack.insert("headroom", headroom);
    auto limiter = rack.value("limiter").toObject();
    limiter.insert("engaged", dsp.limiterGainReductionDb > 0);
    limiter.insert("gainReductionDb", dsp.limiterGainReductionDb);
    rack.insert("limiter", limiter);
    return {{"available", true}, {"peak", telemetry->peak}, {"rms", telemetry->rms}, {"clipped", telemetry->clipped},
            {"pre_limiter_overload", dsp.preLimiterOverload}, {"clippingRisk", dsp.rack.clippingRiskMask != 0 ||
                dsp.preLimiterOverload || telemetry->clipped}, {"rack", rack}};
}

QJsonObject convolutionStatusJson(const ConvolutionStatus &status) {
    return {{"state", status.state}, {"error", status.error}, {"pending_path", status.pendingPath},
            {"sample_rate", status.sampleRate}, {"channels", int(status.channels)}, {"taps", qint64(status.taps)}};
}

Result<ConvolutionSettings> parseConvolutionSettings(const QJsonObject &patch, ConvolutionSettings settings) {
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        if (it.key() == "path" && it->isString()) {
            settings.path = it->toString();
        } else if (it.key() == "enabled" && it->isBool()) {
            settings.enabled = it->toBool();
        } else if (it.key() == "normalize" && it->isBool()) {
            settings.normalize = it->toBool();
        } else if (it.key() == "trim_db" && it->isDouble()) {
            settings.trimDb = it->toDouble();
        } else if (it.key() == "mix" && it->isDouble()) {
            settings.mix = it->toDouble();
        } else {
            return failure("convolution_invalid_parameters");
        }
    }
    if (patch.contains("path") && settings.path.isEmpty() && !patch.contains("enabled"))
        settings.enabled = false;
    if (const auto valid = validateConvolutionSettings(settings); !valid)
        return valid.error();
    return settings;
}

QJsonObject audioSettingsJson(const AudioSettings &settings) {
    QJsonArray gains;
    for (double gain : settings.equalizer.gains)
        gains.append(gain);
    const auto &eq = settings.equalizer;
    QJsonObject equalizer{{"enabled", eq.enabled}, {"auto_headroom", eq.autoHeadroom},
                          {"preamp_db", eq.preampDb}, {"gains", gains}};
    if (eq.parametric) {
        auto parametric = presetJson(eq.parametric->preset);
        parametric.insert("auto_headroom", eq.parametric->autoHeadroom);
        equalizer.insert("parametric", parametric);
    }
    if (eq.parametricMode || eq.parametric)
        equalizer.insert("mode", eq.parametricMode ? "parametric" : "basic");
    QJsonObject json{{"crossfade_seconds", settings.crossfadeSeconds},
                     {"replay_gain", QJsonObject{{"mode", settings.replayGain.mode}, {"preamp_db", settings.replayGain.preampDb}}},
                     {"equalizer", equalizer}, {"effects", effectsJson(settings.effectsRack)}};
    const auto &convolution = settings.convolution;
    json.insert("convolution", QJsonObject{{"path", convolution.path}, {"enabled", convolution.enabled},
                                          {"normalize", convolution.normalize}, {"trim_db", convolution.trimDb},
                                          {"mix", convolution.mix}});
    if (!settings.extensionDsp.nodes.isEmpty() || !settings.extensionDsp.order.isEmpty()) {
        QJsonObject nodes;
        for (auto it = settings.extensionDsp.nodes.begin(); it != settings.extensionDsp.nodes.end(); ++it) {
            QJsonObject parameters;
            for (auto p = it->parameters.begin(); p != it->parameters.end(); ++p)
                parameters.insert(p.key(), p.value());
            nodes.insert(it.key(), QJsonObject{{"enabled", it->enabled}, {"parameters", parameters}});
        }
        json.insert("extension_dsp", QJsonObject{{"nodes", nodes}, {"order", QJsonArray::fromStringList(settings.extensionDsp.order)}});
    }
    if (!settings.eqPresets.empty()) {
        QJsonArray presets;
        for (const auto &saved : settings.eqPresets) {
            auto preset = presetJson(saved.preset);
            preset.insert("name", saved.name);
            presets.append(preset);
        }
        json.insert("eq_presets", presets);
    }
    return json;
}
Result<AudioSettings> parseAudioSettings(const QJsonObject &patch, AudioSettings settings) {
    if (patch.contains("effects") && !readEffects(patch.value("effects"), settings.effectsRack))
        return failure("Invalid DSP rack settings");
    if (patch.contains("extension_dsp")) {
        const auto ext = patch.value("extension_dsp").toObject();
        if (!ext.value("nodes").isObject() || !ext.value("order").isArray())
            return failure("Invalid extension DSP settings");
        settings.extensionDsp = {};
        QSet<QString> ids;
        for (const auto &value : ext.value("order").toArray()) {
            const auto id = value.toString();
            if (id.isEmpty() || ids.contains(id))
                return failure("Invalid extension DSP order");
            ids.insert(id);
            settings.extensionDsp.order.append(id);
        }
        const auto nodes = ext.value("nodes").toObject();
        for (auto it = nodes.begin(); it != nodes.end(); ++it) {
            const auto node = it->toObject();
            if (!node.value("enabled").isBool() || !node.value("parameters").isObject())
                return failure("Invalid extension DSP node settings");
            auto &pref = settings.extensionDsp.nodes[it.key()];
            pref.enabled = node.value("enabled").toBool();
            const auto values = node.value("parameters").toObject();
            for (auto p = values.begin(); p != values.end(); ++p) {
                const auto value = p->toDouble(std::numeric_limits<double>::infinity());
                if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                    return failure("Invalid extension DSP parameter value");
                pref.parameters.insert(p.key(), float(value));
            }
        }
    }
    if (patch.contains("convolution")) {
        if (!patch.value("convolution").isObject())
            return failure("convolution_invalid_parameters");
        const auto parsed = parseConvolutionSettings(patch.value("convolution").toObject(), settings.convolution);
        if (!parsed)
            return parsed.error();
        settings.convolution = parsed.value();
    }
    if (patch.contains("replay_gain")) {
        if (!patch.value("replay_gain").isObject()) return failure("replay_gain must be an object");
        const auto gain = patch.value("replay_gain").toObject();
        if (gain.contains("mode")) {
            if (!gain.value("mode").isString()) return failure("ReplayGain mode must be a string");
            settings.replayGain.mode = gain.value("mode").toString();
        }
        if (gain.contains("preamp_db")) {
            if (!gain.value("preamp_db").isDouble()) return failure("ReplayGain preamp_db must be a number");
            settings.replayGain.preampDb = gain.value("preamp_db").toDouble();
        }
    }
    if (patch.contains("crossfade_seconds")) {
        if (!patch.value("crossfade_seconds").isDouble())
            return failure("crossfade_seconds must be a number");
        settings.crossfadeSeconds = patch.value("crossfade_seconds").toDouble();
    }
    if (patch.contains("eq_presets")) {
        const auto presets = patch.value("eq_presets");
        if (!presets.isArray() || presets.toArray().size() > qsizetype(MaxEqPresets))
            return failure("Invalid EQ preset list");
        settings.eqPresets.clear();
        for (const auto &value : presets.toArray()) {
            const auto saved = value.toObject();
            auto preset = parsePreset(saved);
            if (!preset || !saved.value("name").isString())
                return failure("Invalid EQ preset");
            settings.eqPresets.push_back({saved.value("name").toString(), std::move(*preset)});
        }
    }
    if (patch.contains("equalizer")) {
        if (!patch.value("equalizer").isObject())
            return failure("equalizer must be an object");
        const auto eq = patch.value("equalizer").toObject();
        for (const auto &key : {"enabled", "auto_headroom"}) {
            if (eq.contains(key) && !eq.value(key).isBool())
                return failure(QString::fromUtf8(key) + " must be a boolean");
        }
        if (eq.contains("enabled"))
            settings.equalizer.enabled = eq.value("enabled").toBool();
        if (eq.contains("auto_headroom"))
            settings.equalizer.autoHeadroom = eq.value("auto_headroom").toBool();
        if (eq.contains("preamp_db")) {
            if (!eq.value("preamp_db").isDouble())
                return failure("preamp_db must be a number");
            settings.equalizer.preampDb = eq.value("preamp_db").toDouble();
        }
        if (eq.contains("mode")) {
            const auto mode = eq.value("mode").toString();
            if (mode != "basic" && mode != "parametric")
                return failure("Unknown EQ mode");
            settings.equalizer.parametricMode = mode == "parametric";
        } else if (eq.contains("preset") || eq.contains("gains")) {
            settings.equalizer.parametricMode = false;
        }
        if (eq.contains("parametric")) {
            const auto parameters = eq.value("parametric").toObject();
            auto preset = parsePreset(parameters);
            if (!preset || !parameters.value("auto_headroom").isBool())
                return failure("Invalid parametric equalizer");
            settings.equalizer.parametric = ParametricEqualizer{std::move(*preset),
                                                               parameters.value("auto_headroom").toBool()};
        }
        if (eq.contains("gains") && eq.contains("preset"))
            return failure("Choose gains or preset, not both");
        if (eq.contains("preset")) {
            if (!eq.value("preset").isString())
                return failure("preset must be a string");
            const auto name = eq.value("preset").toString();
            if (!hasBuiltinEqualizerPreset(name))
                return failure("Unknown EQ preset");
            settings.equalizer.gains = equalizerPreset(name);
        }
        if (eq.contains("gains")) {
            if (!eq.value("gains").isArray())
                return failure("gains must contain 31 numbers");
            const auto gains = eq.value("gains").toArray();
            auto readLegacy = [&](auto &legacyGains) -> std::optional<QString> {
                for (qsizetype i = 0; i < gains.size(); ++i) {
                    if (!gains[i].isDouble())
                        return QStringLiteral("gains must contain 31 numbers");
                    const double value = gains[i].toDouble();
                    if (!validEqGain(value))
                        return QStringLiteral("EQ gains must be between -12 and 12");
                    legacyGains[size_t(i)] = value;
                }
                return {};
            };
            if (gains.size() == qsizetype(EqualizerFrequencies.size())) {
                for (qsizetype i = 0; i < gains.size(); ++i) {
                    if (!gains[i].isDouble())
                        return failure("gains must contain 31 numbers");
                    settings.equalizer.gains[size_t(i)] = gains[i].toDouble();
                }
            } else if (gains.size() == qsizetype(audio::Legacy24EqualizerFrequencies.size())) {
                std::array<double, audio::Legacy24EqualizerFrequencies.size()> legacy24{};
                if (const auto err = readLegacy(legacy24))
                    return failure(*err);
                settings.equalizer.gains = audio::migrateEqGains(audio::Legacy24EqualizerFrequencies, legacy24);
            } else if (gains.size() == qsizetype(audio::LegacyEqualizerFrequencies.size())) {
                std::array<double, audio::LegacyEqualizerFrequencies.size()> legacy10{};
                if (const auto err = readLegacy(legacy10))
                    return failure(*err);
                settings.equalizer.gains = audio::migrateLegacyEqGains(legacy10);
            } else {
                return failure("gains must contain 31 numbers");
            }
        }
    }
    auto valid = validateAudioSettings(settings);
    if (!valid)
        return valid.error();
    return settings;
}
} // namespace nekotune
