#include <nekotune/sdk/dsp_registration.h>
#include <nekotune/sdk/extension_plugin.h>
#include <QObject>
#include <array>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace nekotune;

enum class Fault { None, NonFinite, Slow, Exception };

class FixtureNode final : public sdk::IDspNode {
  public:
    explicit FixtureNode(Fault fault) : m_fault(fault) {}
    void prepare(sdk::DspFormat) override {}
    void reset() override {}
    void processBlock(sdk::DspBlock block, sdk::DspParameterSnapshot parameters) override {
        const std::span samples(block.interleaved, std::size_t(block.frames) * block.channels);
        for (auto &sample : samples)
            sample += parameters.values.front();
        switch (m_fault) {
        case Fault::None: break;
        case Fault::NonFinite: samples.back() = std::numeric_limits<float>::quiet_NaN(); break;
        case Fault::Slow: std::this_thread::sleep_for(std::chrono::milliseconds(200)); break;
        case Fault::Exception: throw std::runtime_error("DSP fixture threw");
        }
    }
  private:
    Fault m_fault;
};

class FixtureProvider final : public sdk::IDspProvider {
  public:
    FixtureProvider(const char *id, Fault fault) : m_id(id), m_fault(fault) {}
    sdk::DspNodeDescriptor descriptor() const override {
        static constexpr std::array params{sdk::DspParameterDescriptor{"offset", "Offset", -1, 1, .25f}};
        return {m_id, m_id, params, true};
    }
    std::unique_ptr<sdk::IDspNode> create() override { return std::make_unique<FixtureNode>(m_fault); }
  private:
    const char *m_id;
    Fault m_fault;
};

class DspFixtureExtension final : public QObject, public sdk::IExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID NEKOTUNE_EXTENSION_IID)
    Q_INTERFACES(nekotune::sdk::IExtensionPlugin)
  public:
    void activate(sdk::ExtensionContext &context, sdk::Done done) override {
        auto *facet = sdk::dsp(context);
        if (facet) {
            for (std::size_t i = 0; i < m_providers.size(); ++i) {
                m_registrations[i] = facet->add(m_providers[i]);
                if (!m_registrations[i])
                    break;
            }
            if (m_registrations.back()) {
                done({});
                return;
            }
        }
        done(failure("Unable to register DSP test fixture"));
    }
    void deactivate() override {
        for (auto &registration : m_registrations)
            registration.reset();
    }

  private:
    std::array<FixtureProvider, 4> m_providers{{{"offset", Fault::None}, {"nan", Fault::NonFinite},
                                               {"slow", Fault::Slow}, {"exception", Fault::Exception}}};
    std::array<sdk::RegistrationPtr, 4> m_registrations;
};

#include "plugin.moc"
