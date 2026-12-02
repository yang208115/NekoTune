#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace nekotune::audio {

struct OutputDeviceConfig {
    // The platform's native device identifier and the display name used in the inventory.
    std::string id, name;
    int sampleRate = 0;
    bool isDefault = false;
    bool exclusive = false;
};

struct OutputDeviceFormat {
    int sampleRate = 0;
    int deviceSampleRate = 0;
    std::size_t latencyFrames = 0; // device queue, in callback-rate frames
    bool stereoDevice = false;
    std::string deviceName, driver;
    bool exclusive = false;
};

struct OutputCallbacks {
    void *context = nullptr;
    void (*pull)(void *, std::span<float>) noexcept = nullptr;
    void (*deviceLost)(void *) noexcept = nullptr;
};

// Stereo interleaved float. Lifecycle calls are serialized and never called
// from the audio callback. Pulls may start during start() itself. No callbacks
// may be in flight after close().
class IAudioOutputDevice {
  public:
    virtual ~IAudioOutputDevice() = default;
    virtual OutputDeviceFormat open(const OutputDeviceConfig &config, OutputCallbacks callbacks) = 0;
    virtual bool start() = 0;
    virtual void close() noexcept = 0;
};

std::unique_ptr<IAudioOutputDevice> makeNativeAudioOutputDevice();

constexpr bool canBypassResampler(int sourceRate, int deviceRate, bool matchingLayout,
                                  bool mixing, double playbackRate = 1) noexcept {
    return sourceRate > 0 && sourceRate == deviceRate && matchingLayout && !mixing && playbackRate == 1;
}

} // namespace nekotune::audio
