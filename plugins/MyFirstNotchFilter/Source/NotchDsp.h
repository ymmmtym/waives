#pragma once

#include "WaivesDsp.h"

#include <algorithm>
#include <vector>

namespace waives::notch
{
    // One RBJ notch biquad per channel. The processor retunes the coefficients
    // every few samples from smoothed values, so this class only owns state.
    class Engine
    {
    public:
        void prepare (int numChannels)
        {
            biquads.resize ((size_t) std::max (1, numChannels));
            reset();
        }

        void reset() noexcept
        {
            for (auto& biquad : biquads)
            {
                biquad.setCoefficients (waives::dsp::identity());
                biquad.reset();
            }
        }

        void setCoefficients (const waives::dsp::Coefficients& coefficients) noexcept
        {
            for (auto& biquad : biquads)
                biquad.setCoefficients (coefficients);
        }

        float processChannel (int channel, float input) noexcept
        {
            if (channel < 0 || channel >= (int) biquads.size())
                return input;

            return biquads[(size_t) channel].processSample (input);
        }

    private:
        std::vector<waives::dsp::Biquad> biquads;
    };
}
