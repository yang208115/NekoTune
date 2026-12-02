#include "infrastructure/extensions/capabilities/dsp_registry.h"
#include "infrastructure/extensions/package/extension_manifest.h"
#include "infrastructure/extensions/runtime/call_guard.h"

#include <QSet>
#include <QVariant>
#include <cmath>
#include <stdexcept>

namespace nekotune {
namespace {
class AttributedDspNode final : public sdk::IDspNode {
  public:
    AttributedDspNode(QString extension, std::unique_ptr<sdk::IDspNode> node)
        : m_extension(std::move(extension)), m_node(std::move(node)) {}
    ~AttributedDspNode() override {
        crashguard::Scope guard(m_extension);
        m_node.reset();
    }
    void prepare(sdk::DspFormat format) override { invoke([&] { m_node->prepare(format); }); }
    void reset() override { invoke([&] { m_node->reset(); }); }
    void processBlock(sdk::DspBlock block, sdk::DspParameterSnapshot parameters) override {
        invoke([&] { m_node->processBlock(block, parameters); });
    }

  private:
    template <class F> void invoke(F &&call) {
        const auto outcome = runAttributed(m_extension, std::forward<F>(call));
        if (outcome.error || outcome.hung)
            throw std::runtime_error("Native DSP call failed");
    }
    QString m_extension;
    std::unique_ptr<sdk::IDspNode> m_node;
};
}

DspRegistry::DspRegistry() {
    m_poll.setInterval(100);
    connect(&m_poll, &QTimer::timeout, this, &DspRegistry::pollFaults);
}
DspRegistry::~DspRegistry() {
    for (const auto &entry : std::as_const(m_entries))
        entry.node.lane->revoke();
}

Result<quint64> DspRegistry::add(const QString &extension, const sdk::DspNodeDescriptor &descriptor,
                                 std::unique_ptr<sdk::IDspNode> node, bool running) {
    const auto local = QString::fromUtf8(descriptor.id);
    const auto id = extension + "/" + local;
    const auto name = QString::fromUtf8(descriptor.name).trimmed();
    if (!node || !validExtensionId(local) || local.size() > 80 || name.isEmpty() || name.size() > 80 ||
        descriptor.parameters.size() > audio::MaxExtensionDspParameters)
        return failure("Invalid DSP node descriptor");
    unsigned occupied = 0;
    for (const auto &entry : std::as_const(m_entries)) {
        if (entry.node.id == id)
            return failure("Duplicate DSP node: " + id);
        occupied |= 1u << entry.node.slot;
    }
    unsigned slot = 1;
    while (occupied & (1u << slot))
        ++slot;
    if (slot > audio::MaxExtensionDspNodes)
        return failure("DSP rack extension slots are full");
    QList<ExtensionDspParameter> parameters;
    QSet<QString> seen;
    for (const auto &p : descriptor.parameters) {
        const auto key = QString::fromUtf8(p.id);
        const auto label = QString::fromUtf8(p.name).trimmed();
        if (!validExtensionId(key) || key.size() > 80 || label.isEmpty() || label.size() > 80 ||
            seen.contains(key) || !std::isfinite(p.minimum) || !std::isfinite(p.maximum) || !std::isfinite(p.initial) ||
            p.minimum >= p.maximum || p.initial < p.minimum || p.initial > p.maximum)
            return failure("Invalid DSP parameter descriptor: " + id);
        seen.insert(key);
        parameters.append({key, label, p.minimum, p.maximum, p.initial});
    }

    auto attributed = std::make_unique<AttributedDspNode>(extension, std::move(node));
    auto lane = std::make_shared<audio::ExtensionDspLane>(std::move(attributed));
    const auto registration = ++m_next;
    m_entries.insert(registration, {extension, {id, name, slot, parameters, descriptor.clippingRisk, std::move(lane)},
                                    running});
    if (!m_poll.isActive())
        m_poll.start();
    if (running)
        emit changed();
    return registration;
}

void DspRegistry::remove(quint64 registration) {
    auto it = m_entries.find(registration);
    if (it == m_entries.end())
        return;
    const bool running = it->running;
    it->node.lane->revoke();
    m_entries.erase(it);
    if (m_entries.isEmpty())
        m_poll.stop();
    if (running)
        emit changed();
}

void DspRegistry::removeExtension(const QString &extension) {
    bool changedCatalogue = false;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->extension != extension) {
            ++it;
            continue;
        }
        changedCatalogue |= it->running;
        it->node.lane->revoke();
        it = m_entries.erase(it);
    }
    if (m_entries.isEmpty())
        m_poll.stop();
    if (changedCatalogue)
        emit changed();
}

void DspRegistry::activate(const QString &extension) {
    bool added = false;
    for (auto &entry : m_entries)
        if (entry.extension == extension && !entry.running) {
            entry.running = true;
            added = true;
        }
    if (added)
        emit changed();
}

QList<ExtensionDspDefinition> DspRegistry::nodes() const {
    QList<ExtensionDspDefinition> result;
    for (const auto &entry : m_entries)
        if (entry.running)
            result.append(entry.node);
    return result;
}

QVariantList DspRegistry::status(const QString &extension) const {
    QVariantList result;
    for (const auto &entry : m_entries)
        if (entry.extension == extension && entry.running)
            result.append(QVariantMap{{"id", entry.node.id}, {"name", entry.node.name},
                                      {"available", entry.node.lane->available()},
                                      {"error", dspFaultKey(entry.node.lane->fault())}});
    return result;
}

void DspRegistry::pollFaults() {
    QStringList extensions, messages;
    for (auto &entry : m_entries) {
        const auto fault = entry.node.lane->fault();
        if (fault == entry.reported)
            continue;
        entry.reported = fault;
        QString detail;
        switch (fault) {
        case audio::ExtensionDspFault::Exception: detail = QStringLiteral("node threw an exception"); break;
        case audio::ExtensionDspFault::NonFinite: detail = QStringLiteral("node produced NaN or Inf"); break;
        case audio::ExtensionDspFault::Timeout: detail = QStringLiteral("three consecutive blocks missed their deadline"); break;
        case audio::ExtensionDspFault::None: continue;
        }
        extensions.append(entry.extension);
        messages.append(QStringLiteral("%1: %2 (%3); node bypassed").arg(entry.node.id, dspFaultKey(fault), detail));
    }
    for (qsizetype i = 0; i < extensions.size(); ++i)
        emit diagnostic(extensions[i], messages[i]);
    if (!extensions.isEmpty())
        emit changed();
}

} // namespace nekotune
