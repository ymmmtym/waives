#pragma once

// Bauer-style headphone crossfeed: each output receives a delayed, low-passed
// copy of the opposite channel. The direct path is scaled by 1 / (1 + amount)
// so a mono signal keeps its level instead of gaining 6 dB.
//
// Only prepare() allocates; setCutoff()/setDelay()/process() are audio-thread
// safe and never touch the heap.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::crossfeed
{
    class Crossfeed
    {
    public:
        void prepare (double newSampleRate, float maximumDelayMilliseconds)
        {
            sampleRate = newSampleRate;

            const auto maxSamples = (int) std::ceil (maximumDelayMilliseconds * 0.001
                                                     * (float) newSampleRate) + 4;
            line.prepare (2, maxSamples);
            reset();
        }

        void reset() noexcept
        {
            line.reset();

            for (auto& filter : lowpass)
                filter.reset();
        }

        void setCutoff (float frequency) noexcept
        {
            const auto coefficients = waives::dsp::lowPass (sampleRate, (double) frequency, 0.7071);

            for (auto& filter : lowpass)
                filter.setCoefficients (coefficients);
        }

        /** One sample of delay is the floor, so 0 ms is 0.02 ms at 48 kHz. */
        void setDelay (float milliseconds) noexcept
        {
            delaySamples = std::max (1.0f, milliseconds * 0.001f * (float) sampleRate);
        }

        /** amount is 0..1. At 0 the result is bit-exact passthrough. */
        void process (float leftIn, float rightIn, float amount,
                      float& leftOut, float& rightOut) noexcept
        {
            line.write (0, leftIn);
            line.write (1, rightIn);

            const auto fromRight = lowpass[0].processSample (line.read (1, delaySamples));
            const auto fromLeft  = lowpass[1].processSample (line.read (0, delaySamples));

            line.advance();

            const auto clamped = std::clamp (amount, 0.0f, 1.0f);
            const auto normalise = 1.0f / (1.0f + clamped);

            leftOut  = (leftIn  + clamped * fromRight) * normalise;
            rightOut = (rightIn + clamped * fromLeft)  * normalise;
        }

    private:
        waives::dsp::DelayLine line;
        std::array<waives::dsp::Biquad, 2> lowpass;
        double sampleRate = 48000.0;
        float delaySamples = 1.0f;
    };
}
