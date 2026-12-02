#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace nekotune::sdk {

// UTF-8 descriptor strings remain valid until registration returns.
struct DspParameterDescriptor {
    const char *id;
    const char *name;
    float minimum, maximum, initial;
};
struct DspNodeDescriptor {
    const char *id;
    const char *name;
    std::span<const DspParameterDescriptor> parameters;
    bool clippingRisk;
};
struct DspFormat {
    int sampleRate;
    std::uint32_t channels, maxBlockFrames;
};
struct DspParameterSnapshot {
    std::span<const float> values; // Descriptor order, valid only during the call.
    std::uint64_t revision;
};
struct DspBlock {
    float *interleaved;
    std::uint32_t frames, channels;
};

// One instance is called serially on an isolated host worker. The host may
// abandon a late block. Never retain its pointers or call host facets here.
// Nodes must have independent ownership and may outlive plugin deactivation.
// They introduce no algorithmic latency and must do bounded in-place work.
class IDspNode {
  public:
    virtual ~IDspNode() = default;
    virtual void prepare(DspFormat format) = 0;
    virtual void reset() = 0;
    virtual void processBlock(DspBlock block, DspParameterSnapshot parameters) = 0;
};

class IDspProvider {
  public:
    virtual ~IDspProvider() = default;
    virtual DspNodeDescriptor descriptor() const = 0;
    virtual std::unique_ptr<IDspNode> create() = 0;
};

} // namespace nekotune::sdk
