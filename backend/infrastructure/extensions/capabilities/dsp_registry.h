#pragma once

#include "domain/playback/extension_dsp_settings.h"
#include "domain/result.h"
#include <QObject>
#include <QTimer>
#include <QVariant>

namespace nekotune {

class DspRegistry final : public QObject {
    Q_OBJECT
  public:
    DspRegistry();
    ~DspRegistry() override;
    Result<quint64> add(const QString &extension, const sdk::DspNodeDescriptor &descriptor,
                       std::unique_ptr<sdk::IDspNode> node, bool running);
    void remove(quint64 registration);
    void removeExtension(const QString &extension);
    void activate(const QString &extension);
    QList<ExtensionDspDefinition> nodes() const;
    QVariantList status(const QString &extension) const;

  signals:
    void changed();
    void diagnostic(const QString &extension, const QString &message);

  private:
    struct Entry {
        QString extension;
        ExtensionDspDefinition node;
        bool running;
        audio::ExtensionDspFault reported = audio::ExtensionDspFault::None;
    };
    void pollFaults();
    QMap<quint64, Entry> m_entries;
    quint64 m_next = 0;
    QTimer m_poll;
};

} // namespace nekotune
