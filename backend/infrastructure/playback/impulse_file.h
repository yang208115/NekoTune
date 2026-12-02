#pragma once

#include "audio_engine/convolution.h"
#include "domain/playback/convolution_settings.h"

namespace nekotune {

Result<std::shared_ptr<const audio::PreparedImpulse>> loadImpulseFile(const ConvolutionSettings &settings, int rate,
                                                                       std::stop_token stop);

} // namespace nekotune
