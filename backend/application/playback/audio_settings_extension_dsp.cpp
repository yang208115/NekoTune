#include "application/playback/audio_settings_service.h"

namespace nekotune {
namespace {
int builtinIndex(const QString &id) {
    const auto found = std::find(BuiltinDspIds.begin(), BuiltinDspIds.end(), id);
    return found == BuiltinDspIds.end() ? -1 : int(found - BuiltinDspIds.begin());
}

float parameterValue(const ExtensionDspPreference &pref, const ExtensionDspParameter &parameter) {
    const float saved = pref.parameters.value(parameter.id, parameter.initial);
    return std::isfinite(saved) && saved >= parameter.minimum && saved <= parameter.maximum ? saved : parameter.initial;
}
} // namespace

QStringList AudioSettingsService::effectiveDspOrder() const {
    QStringList known;
    for (auto effect : m_settings.effectsRack.order) {
        const auto found = std::find(audio::BuiltinEffectOrder.begin(), audio::BuiltinEffectOrder.end(), effect);
        known.append(BuiltinDspIds[std::size_t(found - audio::BuiltinEffectOrder.begin())]);
    }
    for (const auto &node : m_dspCatalogue)
        known.append(node.id);
    QStringList order;
    for (const auto &id : m_settings.extensionDsp.order) {
        if (known.removeOne(id))
            order.append(id);
    }
    return order + known;
}

void AudioSettingsService::setExtensionDspCatalogue(QList<ExtensionDspDefinition> nodes) {
    m_dspCatalogue = std::move(nodes);
    publishExtensionDsp();
    emit changed();
}

void AudioSettingsService::publishExtensionDsp() {
    ExtensionDspProgram program;
    if (!m_dspCatalogue.isEmpty()) {
        const auto revision = ++m_parameterRevision;
        QMap<QString, unsigned> indices;
        for (const auto &node : m_dspCatalogue) {
            const auto pref = m_settings.extensionDsp.nodes.value(node.id);
            auto &binding = program.bindings[node.slot - 1];
            binding = {node.id, node.name, node.lane, {}, pref.enabled, node.clippingRisk};
            binding.parameters.revision = revision;
            for (const auto &p : node.parameters)
                binding.parameters.values[binding.parameters.count++] = parameterValue(pref, p);
            indices.insert(node.id, node.slot);
        }
        std::array<unsigned, audio::MaxEffects> order{};
        auto out = order.begin();
        for (const auto &id : effectiveDspOrder()) {
            const int builtin = builtinIndex(id);
            *out++ = builtin >= 0 ? unsigned(audio::BuiltinEffectOrder[std::size_t(builtin)]) : indices.value(id);
        }
        for (unsigned slot = 1; slot <= audio::MaxExtensionDspNodes; ++slot)
            if (program.bindings[slot - 1].id.isEmpty())
                *out++ = slot;
        program.order = order;
    }
    m_backend.setExtensionDspProgram(program);
}

QVariantMap AudioSettingsService::extensionDspStatus() const {
    QVariantMap nodes;
    const bool supported = capabilities().effectsRack;
    for (const auto &node : m_dspCatalogue) {
        const auto pref = m_settings.extensionDsp.nodes.value(node.id);
        QVariantList parameters;
        for (const auto &p : node.parameters)
            parameters.append(QVariantMap{{"id", p.id}, {"name", p.name}, {"minimum", p.minimum}, {"maximum", p.maximum},
                                          {"value", parameterValue(pref, p)}});
        const auto error = dspFaultKey(node.lane->fault());
        nodes.insert(node.id, QVariantMap{{"name", node.name}, {"enabled", supported && pref.enabled && error.isEmpty()},
                                          {"requested_enabled", pref.enabled}, {"error", error}, {"parameters", parameters}});
    }
    return {{"order", effectiveDspOrder()}, {"nodes", nodes}};
}

Result<void> AudioSettingsService::updateExtensionDsp(const QString &id, std::optional<bool> enabled,
                                                      const QMap<QString, double> &values) {
    const auto node = std::find_if(m_dspCatalogue.begin(), m_dspCatalogue.end(),
                                   [&](const auto &candidate) { return candidate.id == id; });
    if (!capabilities().effectsRack || node == m_dspCatalogue.end())
        return failure("DSP node unavailable", ErrorCode::Unavailable);
    if (enabled.value_or(false) && !node->lane->available())
        return failure(dspFaultKey(node->lane->fault()), ErrorCode::Unavailable);
    auto next = m_settings;
    auto &pref = next.extensionDsp.nodes[id];
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto param = std::find_if(node->parameters.begin(), node->parameters.end(),
                                        [&](const auto &p) { return p.id == it.key(); });
        if (param == node->parameters.end() || !std::isfinite(it.value()) ||
            it.value() < param->minimum || it.value() > param->maximum)
            return failure("Invalid DSP parameter: " + it.key());
        pref.parameters.insert(it.key(), float(it.value()));
    }
    if (enabled)
        pref.enabled = *enabled;
    return update(std::move(next));
}

Result<void> AudioSettingsService::reorderExtensionDsp(const QStringList &order) {
    const auto expected = effectiveDspOrder();
    if (!capabilities().effectsRack)
        return failure("DSP rack unavailable", ErrorCode::Unavailable);
    if (order.size() != expected.size() || !std::is_permutation(order.begin(), order.end(), expected.begin()))
        return failure("DSP order must contain each available node exactly once");
    auto next = m_settings;
    auto nextVisible = order.begin();
    QStringList persistedOrder;
    for (const auto &id : m_settings.extensionDsp.order) {
        if (expected.contains(id) && nextVisible != order.end())
            persistedOrder.append(*nextVisible++);
        else if (!expected.contains(id))
            persistedOrder.append(id);
    }
    while (nextVisible != order.end())
        persistedOrder.append(*nextVisible++);
    next.extensionDsp.order = std::move(persistedOrder);
    auto out = next.effectsRack.order.begin();
    for (const auto &id : order) {
        const int builtin = builtinIndex(id);
        if (builtin >= 0)
            *out++ = audio::BuiltinEffectOrder[std::size_t(builtin)];
    }
    return update(std::move(next));
}
} // namespace nekotune
