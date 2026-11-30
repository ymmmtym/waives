#pragma once

// The static gain computer of the compressor, kept separate from the processor
// so the curve can be reasoned about (and tested) on its own.

#include <algorithm>
#include <cmath>

namespace waives::compressor
{
    /** One-pole coefficient for a time constant in milliseconds. */
    inline float timeCoefficient (float milliseconds, double sampleRate) noexcept
    {
        if (sampleRate <= 0.0)
            return 0.0f;

        const auto seconds = std::max (1.0e-4, (double) milliseconds * 0.001);

        return (float) std::exp (-1.0 / (seconds * sampleRate));
    }

    /** Gain change in dB for an input level in dB. Negative means attenuation.
        Above the knee the slope is (1 / ratio - 1); inside the knee the same
        slope is reached quadratically, which is the standard soft-knee curve
        and leaves no corner for the ear to hear. */
    inline float gainChangeDb (float levelDb, float thresholdDb, float ratio,
                               float kneeDb) noexcept
    {
        const auto slope = 1.0f / std::max (1.0f, ratio) - 1.0f;
        const auto over = levelDb - thresholdDb;

        if (kneeDb <= 0.0f)
            return over > 0.0f ? slope * over : 0.0f;

        const auto halfKnee = kneeDb * 0.5f;

        if (over <= -halfKnee)
            return 0.0f;

        if (over >= halfKnee)
            return slope * over;

        const auto kneePosition = over + halfKnee;

        return slope * kneePosition * kneePosition / (2.0f * kneeDb);
    }
}
