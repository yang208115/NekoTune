#include "audio_engine/convolution.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string_view>
#include <vector>

namespace nekotune::audio {
namespace {

constexpr std::size_t Partition = 256;
constexpr std::size_t FftSize = 2 * Partition;
constexpr std::size_t Bins = Partition + 1;
constexpr std::size_t MaxPartitions = MaxImpulseTaps / Partition;
constexpr double Pi = std::numbers::pi;
using Bytes = std::span<const std::byte>;

struct Complex {
    float real = 0, imag = 0;
};

Complex multiply(Complex a, Complex b) noexcept {
    return {a.real * b.real - a.imag * b.imag, a.real * b.imag + a.imag * b.real};
}

class Radix2Fft {
  public:
    Radix2Fft() {
        for (std::size_t i = 0; i < FftSize; ++i) {
            std::size_t reversed = 0;
            for (std::size_t n = FftSize, bits = i; n > 1; n >>= 1, bits >>= 1)
                reversed = (reversed << 1) | (bits & 1);
            m_reverse[i] = reversed;
        }
        for (std::size_t i = 0; i < m_roots.size(); ++i) {
            const double phase = -2 * Pi * double(i) / FftSize;
            m_roots[i] = {float(std::cos(phase)), float(std::sin(phase))};
        }
    }

    void transform(std::array<Complex, FftSize> &data, bool inverse = false) const noexcept {
        for (std::size_t i = 0; i < FftSize; ++i)
            if (i < m_reverse[i])
                std::swap(data[i], data[m_reverse[i]]);
        for (std::size_t length = 2; length <= FftSize; length *= 2) {
            const auto half = length / 2;
            for (std::size_t start = 0; start < FftSize; start += length) {
                for (std::size_t i = 0; i < half; ++i) {
                    auto root = m_roots[i * (FftSize / length)];
                    if (inverse)
                        root.imag = -root.imag;
                    const auto a = data[start + i], b = multiply(root, data[start + half + i]);
                    data[start + i] = {a.real + b.real, a.imag + b.imag};
                    data[start + half + i] = {a.real - b.real, a.imag - b.imag};
                }
            }
        }
    }

  private:
    std::array<std::size_t, FftSize> m_reverse{};
    std::array<Complex, FftSize / 2> m_roots{};
};

bool supportedRate(int rate) noexcept { return rate >= 8000 && rate <= 192000; }

bool tag(Bytes bytes, std::size_t offset, std::string_view id) {
    return std::equal(id.begin(), id.end(), bytes.begin() + offset,
                      [](char a, std::byte b) { return static_cast<unsigned char>(a) == std::to_integer<unsigned char>(b); });
}

template <class T>
T littleEndian(Bytes bytes, std::size_t offset, unsigned count = sizeof(T)) {
    T value = 0;
    for (unsigned i = 0; i < count; ++i)
        value |= T(T(std::to_integer<unsigned>(bytes[offset + i])) << (i * 8));
    return value;
}

struct Wave {
    Bytes data;
    int rate;
    unsigned channels, bits;
    bool floating;
};

ImpulseError parseWave(Bytes wav, Wave &wave) {
    if (wav.size() > MaxImpulseFileBytes)
        return ImpulseError::TooLong;
    if (wav.size() < 12 || !tag(wav, 0, "RIFF") || !tag(wav, 8, "WAVE") ||
        littleEndian<std::uint32_t>(wav, 4) != wav.size() - 8)
        return ImpulseError::InvalidWave;
    Bytes format;
    bool hasFormat = false, hasData = false;
    for (std::size_t pos = 12; pos < wav.size();) {
        if (wav.size() - pos < 8)
            return ImpulseError::InvalidWave;
        const auto size = std::size_t(littleEndian<std::uint32_t>(wav, pos + 4));
        if (size > wav.size() - pos - 8 || (size & 1) > wav.size() - pos - 8 - size)
            return ImpulseError::InvalidWave;
        if (tag(wav, pos, "fmt ")) {
            if (hasFormat)
                return ImpulseError::InvalidWave;
            hasFormat = true;
            format = wav.subspan(pos + 8, size);
        } else if (tag(wav, pos, "data")) {
            if (hasData)
                return ImpulseError::InvalidWave;
            hasData = true;
            wave.data = wav.subspan(pos + 8, size);
        }
        pos += 8 + size + (size & 1);
    }
    if (format.size() < 16 || wave.data.empty())
        return ImpulseError::InvalidWave;
    const auto u16 = [&](std::size_t offset) { return littleEndian<std::uint16_t>(format, offset); };
    const auto u32 = [&](std::size_t offset) { return littleEndian<std::uint32_t>(format, offset); };
    if (format.size() != 16 && (format.size() < 18 || u16(16) > format.size() - 18))
        return ImpulseError::InvalidWave;
    auto encoding = std::uint32_t(u16(0));
    wave.channels = u16(2);
    const auto rate = u32(4);
    if (rate < 8000 || rate > 192000)
        return ImpulseError::UnsupportedRate;
    wave.rate = int(rate);
    wave.bits = u16(14);
    if (encoding == 0xfffe) {
        if (format.size() < 40 || u16(16) < 22 || !u16(18) || u16(18) > wave.bits)
            return ImpulseError::InvalidWave;
        constexpr std::string_view GuidSuffix("\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 12);
        if (!tag(format, 28, GuidSuffix))
            return ImpulseError::UnsupportedWave;
        encoding = u32(24);
        if (encoding == 3 && u16(18) != wave.bits)
            return ImpulseError::InvalidWave;
    }
    wave.floating = encoding == 3;
    if ((wave.channels != 1 && wave.channels != 2 && wave.channels != 4) ||
        (wave.floating ? wave.bits != 32 && wave.bits != 64
                       : encoding != 1 || (wave.bits != 16 && wave.bits != 24 && wave.bits != 32)))
        return ImpulseError::UnsupportedWave;
    const unsigned align = wave.channels * (wave.bits / 8);
    if (u16(12) != align || u32(8) != rate * align || wave.data.size() % align)
        return ImpulseError::InvalidWave;
    return ImpulseError::None;
}

double decode(const Wave &wave, std::size_t index) {
    const auto offset = index * (wave.bits / 8);
    if (wave.floating) {
        if (wave.bits == 64)
            return std::bit_cast<double>(littleEndian<std::uint64_t>(wave.data, offset));
        return std::bit_cast<float>(littleEndian<std::uint32_t>(wave.data, offset));
    }
    const auto sample = littleEndian<std::uint32_t>(wave.data, offset, wave.bits / 8) << (32 - wave.bits);
    return double(std::bit_cast<std::int32_t>(sample)) / 2147483648.;
}

bool resample(std::span<const double> source, const Wave &wave, int rate, std::span<double> output,
              std::stop_token stop) {
    const double step = double(wave.rate) / rate;
    const double cutoff = std::min(1., 1 / step);
    const double radius = 24 / cutoff;
    const auto frames = int(source.size() / wave.channels);
    for (std::size_t i = 0; i < output.size() / wave.channels; ++i) {
        if ((i % Partition == 0) && stop.stop_requested())
            return false;
        const double center = i * step;
        const auto first = std::max(0, int(std::ceil(center - radius)));
        const auto last = std::min(frames - 1, int(std::floor(center + radius)));
        for (int frame = first; frame <= last; ++frame) {
            const double distance = frame - center;
            const double angle = Pi * distance * cutoff;
            const double sinc = angle == 0 ? 1 : std::sin(angle) / angle;
            const double phase = Pi * distance / radius;
            const double window = .42 + .5 * std::cos(phase) + .08 * std::cos(2 * phase);
            // Preserve the gain of the filter, including when increasing its tap rate.
            const double weight = step * cutoff * sinc * window;
            for (unsigned channel = 0; channel < wave.channels; ++channel)
                output[i * wave.channels + channel] += weight * source[std::size_t(frame) * wave.channels + channel];
        }
    }
    return true;
}

float dot(std::span<const float> a, const float *b) noexcept {
    // Independent sums allow SIMD without fast-math assumptions for WAV validation.
    float sum0 = 0, sum1 = 0, sum2 = 0, sum3 = 0;
    std::size_t i = 0;
    for (; i + 3 < a.size(); i += 4) {
        sum0 += a[i] * b[i];
        sum1 += a[i + 1] * b[i + 1];
        sum2 += a[i + 2] * b[i + 2];
        sum3 += a[i + 3] * b[i + 3];
    }
    for (; i < a.size(); ++i)
        sum0 += a[i] * b[i];
    return (sum0 + sum1) + (sum2 + sum3);
}

} // namespace

struct PreparedImpulse {
    ImpulseFormat format;
    std::array<std::array<float, Partition>, 4> head{};
    std::array<std::vector<Complex>, 4> spectra;
    std::array<std::array<int, 2>, 2> paths{};
    std::size_t partitions = 0;
    bool clippingRisk = false;
};

ImpulseFormat impulseFormat(const PreparedImpulse &impulse) noexcept { return impulse.format; }
bool impulseClippingRisk(const PreparedImpulse &impulse) noexcept { return impulse.clippingRisk; }

ImpulsePreparation prepareImpulse(Bytes wav, int sampleRate, bool normalize, double trimDb, std::stop_token stop) {
    if (stop.stop_requested())
        return {{}, ImpulseError::Cancelled};
    if (!supportedRate(sampleRate))
        return {{}, ImpulseError::UnsupportedRate};
    if (!std::isfinite(trimDb) || trimDb < -24 || trimDb > 6)
        return {{}, ImpulseError::NonFinite};
    Wave wave{};
    if (const auto error = parseWave(wav, wave); error != ImpulseError::None)
        return {{}, error};
    const auto samples = wave.data.size() / (wave.bits / 8);
    const auto frames = samples / wave.channels;
    const auto taps = std::size_t((std::uint64_t(frames) * sampleRate + wave.rate - 1) / wave.rate);
    if (frames > MaxImpulseTaps || frames > std::size_t(wave.rate * MaxImpulseSeconds) || taps > MaxImpulseTaps)
        return {{}, ImpulseError::TooLong};
    std::vector<double> source(samples);
    double peak = 0;
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (i % 4096 == 0 && stop.stop_requested())
            return {{}, ImpulseError::Cancelled};
        const auto value = decode(wave, i);
        if (!std::isfinite(value))
            return {{}, ImpulseError::NonFinite};
        source[i] = value;
        peak = std::max(peak, std::abs(value));
    }
    // Scaling before resampling keeps finite Float64 files within numeric range.
    if (normalize && peak > 0)
        for (double &sample : source)
            sample /= peak;
    if (wave.rate != sampleRate) {
        std::vector<double> converted(taps * wave.channels);
        if (!resample(source, wave, sampleRate, converted, stop))
            return {{}, ImpulseError::Cancelled};
        source = std::move(converted);
    }
    peak = 0;
    for (double value : source) {
        if (!std::isfinite(value))
            return {{}, ImpulseError::NonFinite};
        peak = std::max(peak, std::abs(value));
    }
    const auto gain = std::pow(10., trimDb / 20);
    constexpr double MaxCoefficient = std::numeric_limits<float>::max() / (64. * MaxImpulseTaps * MaxImpulseTaps);
    for (auto &value : source) {
        if (normalize && peak > 0)
            value /= peak;
        value *= gain;
        if (std::abs(value) > MaxCoefficient)
            return {{}, ImpulseError::NonFinite};
    }

    auto impulse = std::make_shared<PreparedImpulse>();
    impulse->format = {sampleRate, wave.channels, taps};
    if (wave.channels == 1)
        impulse->paths = {{{0, -1}, {-1, 0}}};
    else if (wave.channels == 2)
        impulse->paths = {{{0, -1}, {-1, 1}}};
    else
        impulse->paths = {{{0, 2}, {1, 3}}}; // WAV order LL, LR, RL, RR (input → output).
    impulse->partitions = (taps - 1) / Partition;
    std::array<double, 4> upperBounds{};
    const Radix2Fft fft;
    for (unsigned channel = 0; channel < wave.channels; ++channel) {
        for (std::size_t i = 0; i < taps; ++i)
            upperBounds[channel] += std::abs(source[i * wave.channels + channel]);
        for (std::size_t i = 0; i < std::min(taps, Partition); ++i)
            impulse->head[channel][i] = float(source[i * wave.channels + channel]);
        auto &spectra = impulse->spectra[channel];
        spectra.resize(impulse->partitions * Bins);
        for (std::size_t partition = 0; partition < impulse->partitions; ++partition) {
            if (stop.stop_requested())
                return {{}, ImpulseError::Cancelled};
            std::array<Complex, FftSize> block{};
            const auto offset = (partition + 1) * Partition;
            for (std::size_t i = 0; i < std::min(Partition, taps - offset); ++i)
                block[i].real = float(source[(offset + i) * wave.channels + channel]);
            fft.transform(block);
            std::copy_n(block.begin(), Bins, spectra.begin() + partition * Bins);
        }
    }
    for (const auto &paths : impulse->paths) {
        double bound = 0;
        for (const int path : paths)
            if (path >= 0)
                bound += upperBounds[path];
        impulse->clippingRisk |= bound > 1 + 1e-6;
    }
    if (stop.stop_requested())
        return {{}, ImpulseError::Cancelled};
    return {std::move(impulse), ImpulseError::None};
}

struct Convolution::Impl {
    Radix2Fft fft;
    const PreparedImpulse *impulse = nullptr;
    int rate = 0;
    std::size_t channels = 0, headIndex = 0, headSeen = 0, position = 0, historyIndex = 0, historyCount = 0;
    std::array<std::array<float, FftSize>, 2> head{}, input{};
    std::array<std::array<float, Partition>, 2> tail{};
    std::array<std::vector<Complex>, 2> history;
    std::array<Complex, FftSize> work{};
    float mix = 1, targetMix = 1;
    std::size_t mixFrames = 0;

    void finishPartition() noexcept {
        const auto partitions = impulse->partitions;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            for (std::size_t i = 0; i < Partition; ++i) {
                work[i] = {historyCount ? input[channel][i] : 0, 0};
                work[i + Partition] = {input[channel][i + Partition], 0};
                input[channel][i] = input[channel][i + Partition];
            }
            fft.transform(work);
            std::copy_n(work.begin(), Bins, history[channel].begin() + historyIndex * Bins);
        }
        historyCount = std::min(partitions, historyCount + 1);
        for (std::size_t out = 0; out < channels; ++out) {
            std::fill_n(work.begin(), Bins, Complex{});
            for (std::size_t in = 0; in < channels; ++in) {
                const int path = impulse->paths[out][in];
                if (path < 0)
                    continue;
                const auto &filter = impulse->spectra[path];
                auto index = historyIndex;
                for (std::size_t part = 0; part < historyCount; ++part) {
                    const auto *x = history[in].data() + index * Bins;
                    const auto *h = filter.data() + part * Bins;
                    for (std::size_t bin = 0; bin < Bins; ++bin) {
                        const auto product = multiply(x[bin], h[bin]);
                        work[bin].real += product.real;
                        work[bin].imag += product.imag;
                    }
                    index = index ? index - 1 : partitions - 1;
                }
            }
            for (std::size_t i = 1; i < Partition; ++i)
                work[FftSize - i] = {work[i].real, -work[i].imag};
            fft.transform(work, true);
            for (std::size_t i = 0; i < Partition; ++i)
                tail[out][i] = work[i + Partition].real / FftSize;
        }
        historyIndex = (historyIndex + 1) % partitions;
    }
};

Convolution::Convolution() : d(std::make_unique<Impl>()) {}
Convolution::~Convolution() = default;

void Convolution::prepare(int rate, std::size_t, std::size_t channels) {
    d->rate = rate;
    d->channels = supportedRate(rate) && channels <= 2 ? channels : 0;
    for (std::size_t i = 0; i < d->channels; ++i)
        d->history[i].resize(MaxPartitions * Bins);
    attach(nullptr, 1);
}

void Convolution::reset() noexcept {
    // The cursors delimit valid history. Old frequency blocks are never read.
    d->headIndex = d->headSeen = d->position = d->historyIndex = d->historyCount = 0;
}

void Convolution::attach(const PreparedImpulse *impulse, float mix) noexcept {
    d->impulse = impulse && impulse->format.sampleRate == d->rate ? impulse : nullptr;
    d->mix = d->targetMix = mix;
    d->mixFrames = 0;
    reset();
}

void Convolution::setMix(float mix, std::size_t rampFrames) noexcept {
    if (d->targetMix == mix)
        return;
    d->targetMix = mix;
    d->mixFrames = rampFrames;
    if (!rampFrames)
        d->mix = mix;
}

bool Convolution::isActive() const noexcept { return d->channels != 0; }
bool Convolution::hasClippingRisk() const noexcept {
    return d->impulse && (d->mix > 0 || d->targetMix > 0) && d->impulse->clippingRisk;
}
std::size_t Convolution::taps() const noexcept { return d->impulse ? d->impulse->format.taps : 0; }
std::size_t Convolution::tailFrames() const noexcept {
    return d->impulse && (d->mix > 0 || d->targetMix > 0) ? d->impulse->format.taps - 1 : 0;
}

void Convolution::processBlock(std::span<float> buffer, std::size_t start, std::size_t frames) noexcept {
    if (!d->impulse || !d->channels)
        return;
    const auto &impulse = *d->impulse;
    const auto channels = d->channels;
    if (start > buffer.size() / channels || frames > buffer.size() / channels - start)
        return;
    for (std::size_t frame = start; frame < start + frames; ++frame) {
        const auto index = d->headIndex = (d->headIndex + Partition - 1) % Partition;
        d->headSeen = std::min({d->headSeen + 1, Partition, impulse.format.taps});
        for (std::size_t i = 0; i < channels; ++i) {
            const float sample = buffer[frame * channels + i];
            d->head[i][index] = d->head[i][index + Partition] = sample;
            if (impulse.partitions)
                d->input[i][d->position + Partition] = sample;
        }
        if (d->mixFrames)
            d->mix = std::lerp(d->mix, d->targetMix, 1.f / float(d->mixFrames--));
        for (std::size_t out = 0; out < channels; ++out) {
            float wet = d->historyCount ? d->tail[out][d->position] : 0;
            for (std::size_t in = 0; in < channels; ++in) {
                const int path = impulse.paths[out][in];
                if (path >= 0)
                    wet += dot(std::span(impulse.head[path]).first(d->headSeen), d->head[in].data() + index);
            }
            auto &sample = buffer[frame * channels + out];
            sample = std::lerp(sample, wet, d->mix);
        }
        if (++d->position == Partition) {
            if (impulse.partitions)
                d->finishPartition();
            d->position = 0;
        }
    }
}

} // namespace nekotune::audio
