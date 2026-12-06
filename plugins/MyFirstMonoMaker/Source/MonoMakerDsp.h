#pragma once

// Linkwitz-Riley low/high split used by the mono maker. Both bands are real
// Butterworth cascades, so the low band below the corner can be replaced by its
// mono sum without leaving a phase-shifted copy of it in the high band. The two
// bands sum to an all-pass, which keeps the magnitude response flat.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::monomaker
{
    enum class Slope
    {
        twentyFourDb = 0,   // LR4: two 2nd-order sections, Q = 0.7071
        fortyEightDb        // LR8: four 2nd-order sections (squared 4th-order Butterworth)
    };

    inline int stageCount (Slope slope) noexcept
    {
        return slope == Slope::fortyEightDb ? 4 : 2;
    }

    class Crossover
    {
    public:
        static constexpr int maxChannels = 2;
        static constexpr int maxStages   = 4;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            lastFrequency = -1.0;
            reset();
        }

        void reset() noexcept
        {
            for (auto& channel : sections)
                for (auto& section : channel)
                {
                    section.low.reset();
                    section.high.reset();
                }
        }

        /** Retunes the split. Changing the slope resets the state because the
            sections are reused with a different order; a frequency change keeps
            the state so a knob move does not click. */
        void setParameters (double frequencyHz, Slope newSlope) noexcept
        {
            const auto slopeChanged = newSlope != slope;

            if (slopeChanged)
            {
                slope = newSlope;
                reset();
            }

            if (! slopeChanged && std::abs (frequencyHz - lastFrequency) < 0.01)
                return;

            lastFrequency = frequencyHz;

            const auto numStages = stageCount (slope);

            // A squared 4th-order Butterworth has each Q twice.
            static constexpr double qs[maxStages] = { 0.54119610, 1.30656296,
                                                      0.54119610, 1.30656296 };

            for (int channel = 0; channel < maxChannels; ++channel)
            {
                for (int stage = 0; stage < numStages; ++stage)
                {
                    auto& section = sections[(size_t) channel][(size_t) stage];
                    const auto q = slope == Slope::twentyFourDb ? 0.70710678 : qs[stage];

                    section.low.setCoefficients (
                        waives::dsp::lowPass (sampleRate, frequencyHz, q));
                    section.high.setCoefficients (
                        waives::dsp::highPass (sampleRate, frequencyHz, q));
                }
            }

            stages = numStages;
        }

        void processSample (int channel, float input, float& low, float& high) noexcept
        {
            auto& chain = sections[(size_t) std::clamp (channel, 0, maxChannels - 1)];

            auto lowValue = input;
            auto highValue = input;

            for (int stage = 0; stage < stages; ++stage)
            {
                lowValue  = chain[(size_t) stage].low.processSample (lowValue);
                highValue = chain[(size_t) stage].high.processSample (highValue);
            }

            low = lowValue;
            high = highValue;
        }

    private:
        struct Section
        {
            waives::dsp::Biquad low;
            waives::dsp::Biquad high;
        };

        std::array<std::array<Section, maxStages>, maxChannels> sections;

        double sampleRate = 48000.0;
        double lastFrequency = -1.0;
        Slope slope = Slope::twentyFourDb;
        int stages = 2;
    };
}
