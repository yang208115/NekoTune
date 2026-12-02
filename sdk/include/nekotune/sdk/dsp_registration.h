#pragma once

#include <nekotune/sdk/dsp_provider.h>
#include <nekotune/sdk/extension_context.h>

namespace nekotune::sdk {

// Optional SDK 3 facet. Query during activate() on the backend thread.
// The host copies the descriptor and takes ownership of the node at add().
class Dsp {
  public:
    virtual ~Dsp() = default;
    virtual RegistrationPtr add(IDspProvider &provider) = 0;
};

inline Dsp *dsp(ExtensionContext &context) noexcept { return dynamic_cast<Dsp *>(&context); }

} // namespace nekotune::sdk
