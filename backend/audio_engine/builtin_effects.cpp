#include "audio_engine/builtin_effects.h"

#include <cmath>
#include <numbers>

namespace nekotune::audio {
namespace {

bool inRange(double value, double low, double high) noexcept {
    return value >= low && value <= high;
}

std::array<double, 4> matrixCoefficients(const ChannelMatrixSettings &settings) noexcept {
    const double left = settings.muteLeft ? 0 : settings.invertLeft ? -1 : 1;
    const double right = settings.muteRight ? 0 : settings.invertRight ? -1 : 1;
    if (settings.mono)
        return {left * .5, left * .5, right * .5, right * .5};
    if (settings.swap)
        return {0, left, right, 0};
    return {left, 0, 0, right};
}

} // namespace

bool validEffects(const EffectSettings &settings) noexcept {
    const auto &c = settings.compressor;
    const auto &x = settings.crossfeed;
    const auto &s = settings.stereoField;
    return inRange(c.thresholdDb, -60, 0) && inRange(c.ratio, 1, 20) && inRange(c.attackMs, .1, 200) &&
           inRange(c.releaseMs, 5, 2000) && inRange(c.kneeDb, 0, 24) && inRange(c.makeupDb, -12, 24) &&
           inRange(c.mix, 0, 1) && inRange(x.amount, 0, 1) && inRange(x.cutoffHz, 20, 20000) &&
           inRange(s.width, 0, 2) && inRange(s.midDb, -12, 12) && inRange(s.sideDb, -12, 12);
}

bool validEffectOrder(const std::array<RackEffect, BuiltinEffectOrder.size()> &order) noexcept {
    return std::is_permutation(order.begin(), order.end(), BuiltinEffectOrder.begin());
}

EffectCoefficients effectCoefficients(const EffectSettings &settings, int rate) noexcept {
    const auto &c = settings.compressor;
    const auto &x = settings.crossfeed;
    const auto &s = settings.stereoField;
    const auto gain = [](double db) { return std::pow(10., db / 20); };
    const auto response = [rate](double ms) { return -std::expm1(-1000. / (rate * ms)); };
    const double cutoff = std::min(x.cutoffHz, rate * .49);
    return {{c.thresholdDb, 1 - 1 / c.ratio, response(c.attackMs), response(c.releaseMs), c.kneeDb,
             gain(c.makeupDb), c.mix},
            {x.amount, -std::expm1(-2 * std::numbers::pi * cutoff / rate)},
            {gain(s.midDb), s.width * gain(s.sideDb)},
            matrixCoefficients(settings.channelMatrix)};
}

void Compressor::processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept {
    for (std::size_t i = start; i < start + frames; ++i) {
        auto frame = pcm.subspan(i * m_channels, m_channels);
        const auto &[threshold, slope, attack, release, knee, makeup, mix] = m_parameters.next();
        float peak = 0;
        for (float sample : frame)
            peak = std::max(peak, std::abs(sample));
        double target = 0;
        if (peak > 0 && slope > 0) {
            const double over = 20 * std::log10(double(peak)) - threshold;
            const double halfKnee = knee * .5;
            if (over >= halfKnee)
                target = over * slope;
            else if (over > -halfKnee)
                target = (over + halfKnee) * (over + halfKnee) * slope / (2 * knee);
        }
        m_reduction += (target - m_reduction) * (target > m_reduction ? attack : release);
        // Avoid keeping an inaudibly small release envelope in denormal range.
        if (m_reduction < 1e-9)
            m_reduction = 0;
        m_peakReduction = std::max(m_peakReduction, float(m_reduction));
        const double wet = makeup * (m_reduction ? std::pow(10., -m_reduction / 20) : 1);
        const double gain = std::lerp(1., wet, mix);
        for (float &sample : frame)
            sample = float(sample * gain);
    }
}

void Crossfeed::processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept {
    for (std::size_t i = start; i < start + frames; ++i) {
        auto frame = pcm.subspan(i * m_channels, m_channels);
        const auto &[amount, alpha] = m_parameters.next();
        const double mid = (double(frame[0]) + frame[1]) * .5;
        const double side = (double(frame[0]) - frame[1]) * .5;
        m_lowSide += (side - m_lowSide) * alpha;
        if (std::abs(m_lowSide) < 1e-24)
            m_lowSide = 0;
        const double filteredSide = std::lerp(side, m_lowSide, amount);
        frame[0] = float(mid + filteredSide);
        frame[1] = float(mid - filteredSide);
    }
}

void StereoField::processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept {
    for (std::size_t i = start; i < start + frames; ++i) {
        auto frame = pcm.subspan(i * m_channels, m_channels);
        const auto &[midGain, sideGain] = m_parameters.next();
        const double mid = (double(frame[0]) + frame[1]) * .5 * midGain;
        const double side = (double(frame[0]) - frame[1]) * .5 * sideGain;
        frame[0] = float(mid + side);
        frame[1] = float(mid - side);
    }
}

void ChannelMatrix::processBlock(std::span<float> pcm, std::size_t start, std::size_t frames) noexcept {
    for (std::size_t i = start; i < start + frames; ++i) {
        auto frame = pcm.subspan(i * m_channels, m_channels);
        const auto &[ll, lr, rl, rr] = m_parameters.next();
        const double left = frame[0], right = frame[1];
        frame[0] = float(ll * left + lr * right);
        frame[1] = float(rl * left + rr * right);
    }
}

} // namespace nekotune::audio
