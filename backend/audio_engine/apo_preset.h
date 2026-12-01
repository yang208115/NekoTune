#pragma once

#include "audio_engine/equalizer.h"

#include <string>
#include <vector>

namespace nekotune::audio {

inline constexpr std::size_t MaxApoTextSize = 64 * 1024;

struct EqPreset {
    double preampDb = 0;
    std::vector<EqBand> bands;
    bool operator==(const EqPreset &) const = default;
};

enum class ApoWarning { Invalid, Unsupported, BandLimit, DuplicatePreamp };
struct ApoDiagnostic {
    std::size_t line;
    ApoWarning reason;
};
struct ApoImport {
    EqPreset preset;
    bool hasPreamp = false;
    std::vector<ApoDiagnostic> warnings;
    std::size_t skipped = 0, unsupported = 0;
};

ApoImport parseApoPreset(std::string_view text);
std::string exportApoPreset(const EqPreset &preset);

} // namespace nekotune::audio
