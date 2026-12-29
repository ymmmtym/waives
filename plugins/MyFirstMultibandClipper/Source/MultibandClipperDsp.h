#pragma once

#include <cmath>

#include "WaivesDsp.h"

namespace waives::dsp
{
    // Linear below the threshold and a tanh shoulder up to the ceiling, so the
    // shape is continuous in value and slope at the threshold and never
    // overshoots the ceiling. A zero-width shoulder degenerates to hard clip.
    inline float softClip (float sample, float ceiling, float threshold) noexcept
    {
        const auto magnitude = std::abs (sample);

        if (magnitude <= threshold)
            return sample;

        const auto shoulder = ceiling - threshold;

        if (shoulder <= 1.0e-6f)
            return sample > 0.0f ? ceiling : -ceiling;

        const auto shaped = threshold + shoulder * std::tanh ((magnitude - threshold) / shoulder);

        return sample > 0.0f ? shaped : -shaped;
    }
}
