#include "audio_engine/audio_output_device.h"

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NULL
#if defined(__APPLE__)
#define MA_NO_RUNTIME_LINKING
#endif
#define MINIAUDIO_IMPLEMENTATION
#include "audio_engine/third_party/miniaudio.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string_view>

namespace nekotune::audio {
namespace {

bool matchesId(ma_backend backend, const ma_device_id &id, std::string_view selected) {
    if (selected.empty())
        return false;
    switch (backend) {
    case ma_backend_pulseaudio: return selected == id.pulse;
    case ma_backend_alsa: return selected == id.alsa;
    case ma_backend_coreaudio: return selected == id.coreaudio;
    case ma_backend_wasapi: {
        // MMDevice IDs are ASCII GUID strings. Qt may supply UTF-8 or raw UTF-16LE.
        std::string endpoint;
        std::string utf16;
        for (const auto *p = id.wasapi; *p; ++p) {
            endpoint += char(*p);
            utf16 += char(*p);
            utf16 += char(*p >> 8);
        }
        if (selected == endpoint || selected == utf16)
            return true;
        utf16.append(2, '\0');
        return selected == utf16;
    }
    default: return false;
    }
}

class NativeAudioOutputDevice final : public IAudioOutputDevice {
  public:
    ~NativeAudioOutputDevice() override { close(); }

    OutputDeviceFormat open(const OutputDeviceConfig &config, OutputCallbacks callbacks) override {
        close();
#if defined(_WIN32)
        constexpr ma_backend backends[]{ma_backend_wasapi};
#elif defined(__APPLE__)
        constexpr ma_backend backends[]{ma_backend_coreaudio};
#elif defined(__linux__)
        // The Pulse protocol is also served by PipeWire's pipewire-pulse.
        constexpr ma_backend backends[]{ma_backend_pulseaudio, ma_backend_alsa};
#else
        constexpr ma_backend backends[]{ma_backend_jack, ma_backend_oss, ma_backend_sndio, ma_backend_audio4};
#endif
        if (!callbacks.pull || config.sampleRate < 0)
            return {};
        m_callbacks = callbacks;
        for (const auto backend : backends) {
            if (config.exclusive && backend != ma_backend_wasapi)
                continue;
            if (ma_context_init(&backend, 1, nullptr, &m_context) != MA_SUCCESS)
                continue;
            m_contextOpen = true;
            if (openSelectedDevice(config))
                return deviceFormat();
            close();
        }
        return {};
    }

    bool start() override {
        if (!m_deviceOpen)
            return false;
        m_reportLoss.store(true, std::memory_order_release);
        if (ma_device_start(&m_device) == MA_SUCCESS)
            return true;
        m_reportLoss.store(false, std::memory_order_release);
        return false;
    }

    void close() noexcept override {
        m_reportLoss.store(false, std::memory_order_release);
        if (m_deviceOpen)
            ma_device_uninit(&m_device);
        if (m_contextOpen)
            ma_context_uninit(&m_context);
        m_deviceOpen = m_contextOpen = false;
    }

  private:
    bool openSelectedDevice(const OutputDeviceConfig &request) {
        std::optional<ma_device_id> selected;
        if (!request.id.empty() || !request.name.empty()) {
            ma_device_info *devices = nullptr;
            ma_uint32 count = 0;
            if (ma_context_get_devices(&m_context, &devices, &count, nullptr, nullptr) == MA_SUCCESS) {
                const ma_device_info *nameMatch = nullptr;
                unsigned matches = 0;
                for (ma_uint32 i = 0; i < count; ++i) {
                    const auto &candidate = devices[i];
                    if (matchesId(m_context.backend, candidate.id, request.id)) {
                        selected = candidate.id;
                        break;
                    }
                    if (candidate.name == request.name) {
                        nameMatch = &candidate;
                        ++matches;
                    }
                }
                // An inventory from a different API may identify the same
                // endpoint with a different ID. Accept only a unique name.
                if (!selected && matches == 1)
                    selected = nameMatch->id;
            }
        }
        // Fall back to a different API only when it identifies the same
        // endpoint. An unqualified default request can use its default.
        if (!selected && (!request.isDefault || !request.id.empty()))
            return false;

        auto config = ma_device_config_init(ma_device_type_playback);
        config.playback.pDeviceID = selected ? &*selected : nullptr;
        config.playback.format = ma_format_f32;
        config.playback.channels = 2;
        config.playback.shareMode = request.exclusive ? ma_share_mode_exclusive : ma_share_mode_shared;
        config.sampleRate = request.exclusive ? 0 : ma_uint32(request.sampleRate);
        config.periodSizeInMilliseconds = 10;
        config.periods = 3;
        config.noFixedSizedCallback = MA_TRUE;
        config.noPreSilencedOutputBuffer = MA_TRUE;
        config.wasapi.noAutoConvertSRC = MA_TRUE;
        config.wasapi.noAutoStreamRouting = MA_TRUE;
        config.alsa.noAutoResample = MA_TRUE;
        config.pulse.pStreamNamePlayback = "NekoTune";
        config.pUserData = this;
        config.dataCallback = [](ma_device *device, void *output, const void *, ma_uint32 frames) {
            auto &self = *static_cast<NativeAudioOutputDevice *>(device->pUserData);
            self.m_callbacks.pull(self.m_callbacks.context, {static_cast<float *>(output), std::size_t(frames) * 2});
        };
        config.notificationCallback = [](const ma_device_notification *event) {
            auto &self = *static_cast<NativeAudioOutputDevice *>(event->pDevice->pUserData);
            if ((event->type == ma_device_notification_type_stopped ||
                 event->type == ma_device_notification_type_rerouted) &&
                self.m_reportLoss.exchange(false, std::memory_order_acq_rel) && self.m_callbacks.deviceLost)
                self.m_callbacks.deviceLost(self.m_callbacks.context);
        };
        m_deviceOpen = ma_device_init(&m_context, &config, &m_device) == MA_SUCCESS;
        return m_deviceOpen;
    }

    OutputDeviceFormat deviceFormat() const {
        const auto &playback = m_device.playback;
        auto queued = std::uint64_t(playback.internalPeriodSizeInFrames) * playback.internalPeriods;
#if defined(MA_HAS_PULSEAUDIO)
        if (m_context.backend == ma_backend_pulseaudio) {
            // Read negotiated attributes before start(), while the Pulse
            // mainloop is idle. tlength is the target queue with ADJUST_LATENCY.
            const auto getAttributes = reinterpret_cast<ma_pa_stream_get_buffer_attr_proc>(
                m_context.pulse.pa_stream_get_buffer_attr);
            const auto *attributes = getAttributes(static_cast<ma_pa_stream *>(m_device.pulse.pStreamPlayback));
            if (attributes && attributes->tlength != 0 && attributes->tlength != ma_uint32(-1))
                queued = attributes->tlength / ma_get_bytes_per_frame(playback.internalFormat, playback.internalChannels);
        }
#endif
#if defined(MA_HAS_WASAPI)
        if (m_context.backend == ma_backend_wasapi && m_device.wasapi.actualBufferSizeInFramesPlayback > 0)
            queued = m_device.wasapi.actualBufferSizeInFramesPlayback;
#endif
        const auto rate = playback.internalSampleRate;
        queued += ma_data_converter_get_output_latency(&playback.converter);
        const auto latency = (queued * m_device.sampleRate + std::max(rate, 1u) - 1) / std::max(rate, 1u);
        return {int(m_device.sampleRate), int(rate), std::size_t(latency),
                playback.internalChannels == 2 && playback.internalChannelMap[0] == MA_CHANNEL_FRONT_LEFT &&
                    playback.internalChannelMap[1] == MA_CHANNEL_FRONT_RIGHT,
                playback.name, ma_get_backend_name(m_context.backend), playback.shareMode == ma_share_mode_exclusive};
    }

    ma_context m_context{};
    ma_device m_device{};
    OutputCallbacks m_callbacks;
    bool m_contextOpen = false, m_deviceOpen = false;
    std::atomic<bool> m_reportLoss{false};
};

} // namespace

std::unique_ptr<IAudioOutputDevice> makeNativeAudioOutputDevice() {
    return std::make_unique<NativeAudioOutputDevice>();
}

} // namespace nekotune::audio
