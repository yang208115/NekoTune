#include "audio_engine/apo_preset.h"

#include <charconv>
#include <locale>
#include <optional>
#include <sstream>

namespace nekotune::audio {
namespace {
constexpr std::array<std::string_view, 6> ApoTypes{"PK", "LSC", "HSC", "LPQ", "HPQ", "NO"};

std::string_view trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}

bool sameWord(std::string_view left, std::string_view right) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    if (left.size() != right.size())
        return false;
    for (std::size_t i = 0; i < left.size(); ++i)
        if (lower(left[i]) != lower(right[i]))
            return false;
    return true;
}

std::string_view word(std::string_view &text) {
    text = trim(text);
    const auto token = text.substr(0, text.find_first_of(" \t\r"));
    text.remove_prefix(token.size());
    return token;
}

bool number(std::string_view &text, double &value) {
    auto token = word(text);
    if (token.starts_with('+'))
        token.remove_prefix(1);
    if (token.empty())
        return false;
    const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
    return error == std::errc{} && end == token.data() + token.size();
}

std::optional<ApoWarning> parseFilter(std::string_view text, EqBand &band) {
    const auto state = word(text);
    if (!sameWord(state, "ON") && !sameWord(state, "OFF"))
        return ApoWarning::Invalid;
    band.enabled = sameWord(state, "ON");
    const auto type = word(text);
    std::size_t index = 0;
    while (index < ApoTypes.size() && !sameWord(type, ApoTypes[index]))
        ++index;
    if (sameWord(type, "LS")) index = std::size_t(EqType::LowShelf);
    if (sameWord(type, "HS")) index = std::size_t(EqType::HighShelf);
    if (sameWord(type, "LP")) index = std::size_t(EqType::LowPass);
    if (sameWord(type, "HP")) index = std::size_t(EqType::HighPass);
    if (index == ApoTypes.size())
        return type.empty() ? ApoWarning::Invalid : ApoWarning::Unsupported;
    auto &filter = band.filter;
    filter.type = EqType(index);
    if (!sameWord(word(text), "Fc") || !number(text, filter.frequencyHz) || !sameWord(word(text), "Hz"))
        return ApoWarning::Invalid;
    auto field = word(text);
    if (sameWord(field, "Gain")) {
        if (!number(text, filter.gainDb) || !sameWord(word(text), "dB"))
            return ApoWarning::Invalid;
        field = word(text);
    } else if (hasGain(filter.type)) {
        return ApoWarning::Invalid;
    }
    if (sameWord(field, "Q")) {
        if (!number(text, filter.q))
            return ApoWarning::Invalid;
        field = word(text);
    } else if (filter.type == EqType::Peaking && field.empty()) {
        return ApoWarning::Invalid;
    }
    if (!field.empty())
        return ApoWarning::Unsupported;
    if (!validEqBand(band))
        return ApoWarning::Invalid;
    return {};
}
} // namespace

ApoImport parseApoPreset(std::string_view text) {
    ApoImport result;
    if (text.starts_with("\xef\xbb\xbf"))
        text.remove_prefix(3);
    for (std::size_t line = 1; !text.empty(); ++line) {
        auto content = text.substr(0, text.find('\n'));
        text.remove_prefix(content.size() + (content.size() < text.size()));
        content = trim(content.substr(0, content.find('#')));
        if (content.empty())
            continue;
        const auto warn = [&](ApoWarning warning) {
            result.warnings.push_back({line, warning});
            if (warning == ApoWarning::Unsupported)
                ++result.unsupported;
            else
                ++result.skipped;
        };
        const auto colon = content.find(':');
        if (colon == std::string_view::npos) {
            warn(ApoWarning::Invalid);
            continue;
        }
        auto command = content.substr(0, colon);
        auto args = content.substr(colon + 1);
        const auto name = word(command);
        if (sameWord(name, "Preamp") && trim(command).empty()) {
            double gain;
            if (!number(args, gain) || !sameWord(word(args), "dB") || !trim(args).empty() ||
                !(gain >= -12 && gain <= 12)) {
                warn(ApoWarning::Invalid);
            } else if (result.hasPreamp) {
                warn(ApoWarning::DuplicatePreamp);
            } else {
                result.hasPreamp = true;
                result.preset.preampDb = gain;
            }
        } else if (sameWord(name, "Filter")) {
            const auto index = word(command);
            if (index.find_first_not_of("0123456789") != std::string_view::npos || !trim(command).empty()) {
                warn(ApoWarning::Invalid);
                continue;
            }
            EqBand band;
            if (const auto problem = parseFilter(args, band))
                warn(*problem);
            else if (result.preset.bands.size() == MaxEqBands)
                warn(ApoWarning::BandLimit);
            else
                result.preset.bands.push_back(band);
        } else {
            warn(ApoWarning::Unsupported);
        }
    }
    return result;
}

std::string exportApoPreset(const EqPreset &preset) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text.precision(17);
    text << "Preamp: " << preset.preampDb << " dB\n";
    for (const auto &band : preset.bands) {
        const auto &filter = band.filter;
        text << "Filter: " << (band.enabled ? "ON " : "OFF ") << ApoTypes[std::size_t(filter.type)]
             << " Fc " << filter.frequencyHz << " Hz";
        if (hasGain(filter.type) || filter.gainDb != 0)
            text << " Gain " << filter.gainDb << " dB";
        text << " Q " << filter.q << '\n';
    }
    return text.str();
}
} // namespace nekotune::audio
