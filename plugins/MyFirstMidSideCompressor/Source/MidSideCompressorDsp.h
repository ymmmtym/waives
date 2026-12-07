#pragma once

// Peak compressor for one channel of a mid/side pair. The static curve is
// exactly unity below the threshold, so quiet material and silence pass
// untouched; above it the level is pulled down by 1 - 1/ratio.

#include <algorithm>
#include <cmath>

namespace waives::midside
{
    class Compressor
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            reset();
        }

        void reset() noexcept { envelope = 0.0f; }

        // Only called per block: both are exponentials, not sample-rate work.
        void setTimeConstants (float attackMilliseconds, float releaseMilliseconds) noexcept
        {
            attackCoefficient  = coefficientFor (attackMilliseconds);
            releaseCoefficient = coefficientFor (releaseMilliseconds);
        }

        void setCurve (float thresholdDecibels, float ratio) noexcept
        {
            threshold = thresholdDecibels;

            // A ratio of 1 must be bit-exact unity, so it is a flag rather
            // than a slope of zero that still costs a pow() per sample.
            unity = ! (ratio > 1.0f);
            slope = unity ? 0.0f : 1.0f / ratio - 1.0f;
        }

        float gainFor (float sample) noexcept
        {
            const auto magnitude = std::abs (sample);

            envelope += (magnitude - envelope)
                        * (magnitude > envelope ? attackCoefficient : releaseCoefficient);

            if (envelope < 1.0e-9f)
                envelope = 0.0f;

            if (unity || envelope <= 0.0f)
                return 1.0f;

            const auto level = 20.0f * std::log10 (envelope);

            if (level <= threshold)
                return 1.0f;

            return std::pow (10.0f, slope * (level - threshold) * 0.05f);
        }

        float getEnvelope() const noexcept { return envelope; }

    private:
        float coefficientFor (float milliseconds) const noexcept
        {
            const auto seconds = std::max (1.0e-4f, milliseconds * 0.001f);
            return 1.0f - std::exp (-1.0f / (seconds * (float) sampleRate));
        }

        double sampleRate = 48000.0;
        float envelope = 0.0f;
        float attackCoefficient = 0.0f;
        float releaseCoefficient = 0.0f;
        float threshold = 0.0f;
        float slope = 0.0f;
        bool unity = true;
    };
}
