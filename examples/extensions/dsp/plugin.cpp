#include <nekotune/sdk/dsp_registration.h>
#include <nekotune/sdk/extension_plugin.h>
#include <QObject>
#include <array>

using namespace nekotune;

class GainNode final : public sdk::IDspNode {
  public:
    void prepare(sdk::DspFormat) override {}
    void reset() override {}
    void processBlock(sdk::DspBlock block, sdk::DspParameterSnapshot parameters) override {
        const float gain = parameters.values.front();
        const std::span samples(block.interleaved, std::size_t(block.frames) * block.channels);
        for (auto &sample : samples)
            sample *= gain;
    }
};

class GainProvider final : public sdk::IDspProvider {
  public:
    sdk::DspNodeDescriptor descriptor() const override {
        static constexpr std::array parameters{sdk::DspParameterDescriptor{"gain", "Gain multiplier", 0, 2, 1}};
        return {"gain", "Gain", parameters, true};
    }
    std::unique_ptr<sdk::IDspNode> create() override { return std::make_unique<GainNode>(); }
};

class GainExtension final : public QObject, public sdk::IExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID NEKOTUNE_EXTENSION_IID)
    Q_INTERFACES(nekotune::sdk::IExtensionPlugin)
  public:
    void activate(sdk::ExtensionContext &context, sdk::Done done) override {
        if (auto *facet = sdk::dsp(context))
            m_registration = facet->add(m_provider);
        if (m_registration)
            done({});
        else
            done(failure("Gain DSP registration unavailable", ErrorCode::Unavailable));
    }
    void deactivate() override { m_registration.reset(); }

  private:
    GainProvider m_provider;
    sdk::RegistrationPtr m_registration;
};

#include "plugin.moc"
