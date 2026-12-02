#include "application/playback/audio_settings_service.h"

#include <exception>
#include <utility>

namespace nekotune {

AudioSettingsService::~AudioSettingsService() { shutdown(); }

void AudioSettingsService::shutdown() {
    if (m_stopping)
        return;
    m_stopping = true;
    cancelImpulse();
    m_impulsePool.waitForDone();
}

ConvolutionStatus AudioSettingsService::convolutionStatus() const {
    auto status = m_convolutionStatus;
    if (m_preparedImpulse) {
        const auto format = audio::impulseFormat(*m_preparedImpulse);
        status.sampleRate = format.sampleRate;
        status.channels = format.channels;
        status.taps = format.taps;
    }
    return status;
}

void AudioSettingsService::updateConvolution(ConvolutionSettings settings, bool reload, ConvolutionCompletion done) {
    if (m_stopping || !m_loadImpulse || !capabilities().effectsRack) {
        done(failure("convolution_unavailable", ErrorCode::Unavailable));
        return;
    }
    if (const auto valid = validateConvolutionSettings(settings); !valid) {
        done(valid);
        return;
    }
    const int rate = convolutionRate();
    const bool available = m_preparedImpulse && audio::impulseFormat(*m_preparedImpulse).sampleRate == rate;
    if (settings.path.isEmpty() || (!reload && settings.sameImpulse(m_settings.convolution) &&
                                    (available || !settings.enabled))) {
        cancelImpulse();
        const auto impulse = settings.path.isEmpty() ? Impulse{} : m_preparedImpulse;
        auto result = commitConvolution(settings, impulse, true);
        if (!result) {
            m_convolutionStatus = {QStringLiteral("error"), result.error().message};
            emit changed();
        } else if (!settings.path.isEmpty() && !available) {
            m_impulseRate = 0;
            refreshConvolution();
        }
        done(result);
        return;
    }
    startImpulse({std::move(settings), std::move(done), true}, rate);
}

void AudioSettingsService::refreshConvolution() {
    if (m_stopping)
        return;
    if (!m_loadImpulse || !capabilities().effectsRack) {
        cancelImpulse();
        m_impulseRate = 0;
        m_convolutionStatus = {m_settings.convolution.path.isEmpty() ? QStringLiteral("empty")
                                                                     : QStringLiteral("unavailable")};
        return;
    }
    const int rate = convolutionRate();
    if (m_pendingImpulse) {
        if (rate != m_impulseRate) {
            auto pending = std::exchange(m_pendingImpulse, std::nullopt);
            startImpulse(std::move(*pending), rate);
        }
    } else if (!m_settings.convolution.path.isEmpty() && rate != m_impulseRate) {
        if (m_preparedImpulse && audio::impulseFormat(*m_preparedImpulse).sampleRate == rate) {
            m_impulseRate = rate;
            commitConvolution(m_settings.convolution, m_preparedImpulse, false);
        } else {
            startImpulse({m_settings.convolution, {}, false}, rate);
        }
    }
}

void AudioSettingsService::cancelImpulse() {
    ++m_impulseRevision;
    m_impulseStop.request_stop();
    m_impulsePool.clear();
    auto pending = std::exchange(m_pendingImpulse, std::nullopt);
    if (pending && pending->done)
        pending->done(failure("convolution_cancelled", ErrorCode::Cancelled));
}

void AudioSettingsService::startImpulse(PendingImpulse pending, int rate) {
    cancelImpulse();
    m_impulseStop = std::stop_source{};
    const auto stop = m_impulseStop.get_token();
    const auto settings = pending.settings;
    const auto revision = m_impulseRevision;
    m_pendingImpulse = std::move(pending);
    m_impulseRate = rate;
    m_convolutionStatus = {QStringLiteral("loading"), {}, settings.path};
    m_impulsePool.start([this, loader = m_loadImpulse, settings, revision, rate, stop] {
        auto result = [&]() -> Result<Impulse> {
            try {
                return loader(settings, rate, stop);
            } catch (const std::exception &) {
                return failure("convolution_prepare_failed");
            }
        }();
        if (!stop.stop_requested()) {
            // shutdown() joins the worker before this QObject is destroyed.
            QMetaObject::invokeMethod(this, [this, revision, result = std::move(result)]() mutable {
                completeImpulse(revision, std::move(result));
            }, Qt::QueuedConnection);
        }
    });
    emit changed();
}

void AudioSettingsService::completeImpulse(quint64 revision, Result<Impulse> result) {
    if (revision != m_impulseRevision || !m_pendingImpulse)
        return;
    auto pending = std::exchange(m_pendingImpulse, std::nullopt);
    auto committed = result && result.value()
        ? commitConvolution(pending->settings, std::move(result.value()), pending->persist)
        : Result<void>(result ? failure("convolution_prepare_failed") : result.error());
    if (!committed) {
        m_convolutionStatus = {QStringLiteral("error"), committed.error().message};
        emit changed();
    }
    // A failed replacement can coincide with device-rate negotiation.
    // Reprepare the confirmed file for the new rate if it cannot run yet.
    if (!committed && pending->persist && !m_pendingImpulse && !m_settings.convolution.path.isEmpty() &&
        !pending->settings.sameImpulse(m_settings.convolution) &&
        (!m_preparedImpulse || audio::impulseFormat(*m_preparedImpulse).sampleRate != convolutionRate())) {
        m_impulseRate = 0;
        refreshConvolution();
    }
    if (pending->done)
        pending->done(committed);
}

Result<void> AudioSettingsService::commitConvolution(const ConvolutionSettings &settings, Impulse impulse, bool persist) {
    if (persist && settings != m_settings.convolution) {
        auto next = m_settings;
        next.convolution = settings;
        if (m_save && !m_save(next))
            return failure("convolution_save_failed", ErrorCode::Storage);
        m_settings.convolution = settings;
    }
    m_preparedImpulse = std::move(impulse);
    m_backend.setConvolution({m_preparedImpulse, settings.enabled, float(settings.mix)});
    m_convolutionStatus = {m_preparedImpulse ? QStringLiteral("ready") : QStringLiteral("empty")};
    emit changed();
    return {};
}

} // namespace nekotune
