#pragma once

#include "WaivesDsp.h"

#include <array>

namespace waives::adaptiveeq
{
    // Complementary three-band split: a 4th-order Butterworth low pass for the
    // low band, then the remainder split again into mid and high. Summing the
    // three bands with equal gains returns the input, so a neutral setting stays
    // transparent instead of turning into an all-pass.
    class BandSplit
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            reset();
        }

        void reset() noexcept
        {
            for (auto& filter : lowStages)
                filter.reset();

            for (auto& filter : highStages)
                filter.reset();
        }

        void setCrossovers (double lowHz, double highHz) noexcept
        {
            const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, lowHz, butterworthQ);
            const auto highCoefficients = waives::dsp::highPass (sampleRate, highHz, butterworthQ);

            for (size_t index = 0; index < lowStages.size(); ++index)
            {
                lowStages[index].setCoefficients (lowCoefficients);
                highStages[index].setCoefficients (highCoefficients);
            }
        }

        void processSample (int channel, float input,
                            float& low, float& mid, float& high) noexcept
        {
            const auto base = (size_t) (channel == 1 ? 2 : 0);

            auto lowBand = lowStages[base].processSample (input);
            lowBand = lowStages[base + 1].processSample (lowBand);

            const auto rest = input - lowBand;

            auto highBand = highStages[base].processSample (rest);
            highBand = highStages[base + 1].processSample (highBand);

            low = lowBand;
            high = highBand;
            mid = rest - highBand;
        }

    private:
        static constexpr double butterworthQ = 0.7071067811865476;

        // Two cascaded biquads per channel, i.e. 4th order.
        std::array<waives::dsp::Biquad, 4> lowStages;
        std::array<waives::dsp::Biquad, 4> highStages;

        double sampleRate = 48000.0;
    };
}
