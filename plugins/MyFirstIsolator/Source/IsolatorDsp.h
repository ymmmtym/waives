#pragma once

// Three-band Linkwitz-Riley split for the isolator. Each crossover is two
// cascaded Butterworth sections (LR4), whose low and high outputs sum to an
// all-pass: the three bands at unity gain therefore rebuild a flat magnitude,
// which is what makes a band kill audible as a band removal and nothing else.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::isolator
{
    class ThreeBandSplitter
    {
    public:
        static constexpr int maxChannels = 2;
        static constexpr int stagesPerCrossover = 2;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
            lastLow = -1.0;
            lastHigh = -1.0;
            reset();
        }

        void reset() noexcept
        {
            for (auto& channel : sections)
                for (auto& stage : channel)
                    for (auto& filter : stage)
                        filter.reset();
        }

        /** Retunes both crossovers. The filter state is kept so a knob move
            cannot click; only the coefficients change. */
        void setCrossovers (double lowHz, double highHz) noexcept
        {
            // A mid band squeezed to nothing would just be a hole in the sum.
            highHz = std::max (highHz, lowHz * 1.2);

            if (std::abs (lowHz - lastLow) < 0.01 && std::abs (highHz - lastHigh) < 0.01)
                return;

            lastLow = lowHz;
            lastHigh = highHz;

            for (auto& channel : sections)
            {
                for (auto& stage : channel)
                {
                    stage[lowPass].setCoefficients (
                        waives::dsp::lowPass (sampleRate, lowHz, butterworthQ));
                    stage[lowRest].setCoefficients (
                        waives::dsp::highPass (sampleRate, lowHz, butterworthQ));
                    stage[midLowPass].setCoefficients (
                        waives::dsp::lowPass (sampleRate, highHz, butterworthQ));
                    stage[highPass].setCoefficients (
                        waives::dsp::highPass (sampleRate, highHz, butterworthQ));
                }
            }
        }

        void processSample (int channel, float input, float& low, float& mid, float& high) noexcept
        {
            auto& channelSections = sections[(size_t) std::clamp (channel, 0, maxChannels - 1)];
            auto& first = channelSections[0];
            auto& second = channelSections[1];

            low = second[lowPass].processSample (first[lowPass].processSample (input));

            const auto rest = second[lowRest].processSample (first[lowRest].processSample (input));
            mid = second[midLowPass].processSample (first[midLowPass].processSample (rest));
            high = second[highPass].processSample (first[highPass].processSample (rest));
        }

    private:
        enum FilterIndex { lowPass = 0, lowRest = 1, midLowPass = 2, highPass = 3 };

        static constexpr double butterworthQ = 0.70710678118654752;

        std::array<std::array<std::array<waives::dsp::Biquad, 4>, stagesPerCrossover>,
                   maxChannels> sections;

        double sampleRate = 48000.0;
        double lastLow = -1.0;
        double lastHigh = -1.0;
    };
}
