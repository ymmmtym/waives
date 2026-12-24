#pragma once

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace waives::lowcut
{
    inline constexpr int maxStages = 4;

    // Section Qs of a maximally flat (Butterworth) cascade of `numStages`
    // biquads, so 1..4 stages give 12..48 dB/oct without a bump at the corner.
    inline double stageQ (int stage, int numStages) noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        return 1.0 / (2.0 * std::cos (pi * (2.0 * stage - 1.0) / (4.0 * numStages)));
    }

    class Engine
    {
    public:
        void prepare (int numChannels)
        {
            stages.assign ((size_t) std::max (1, numChannels), Chain {});
            activeStages = 0;
            reset();
        }

        void reset() noexcept
        {
            for (auto& chain : stages)
                for (auto& biquad : chain)
                    biquad.reset();
        }

        void setParameters (double sampleRate, double frequency, double resonance,
                            int numStages) noexcept
        {
            numStages = std::clamp (numStages, 1, maxStages);

            if (numStages != activeStages)
            {
                // A stage that has been sitting idle holds stale state, which
                // would ring the moment it rejoins the cascade.
                reset();
                activeStages = numStages;
            }

            for (int stage = 0; stage < maxStages; ++stage)
            {
                const auto q = stage < numStages
                                   ? stageQ (stage + 1, numStages) * resonance
                                   : 0.7071067811865476;
                coefficients[(size_t) stage] = waives::dsp::highPass (sampleRate, frequency, q);
            }

            for (auto& chain : stages)
                for (int stage = 0; stage < maxStages; ++stage)
                    chain[(size_t) stage].setCoefficients (coefficients[(size_t) stage]);
        }

        float processChannel (int channel, float input) noexcept
        {
            if (channel < 0 || channel >= (int) stages.size())
                return input;

            auto& chain = stages[(size_t) channel];
            auto output = input;

            for (int stage = 0; stage < activeStages; ++stage)
                output = chain[(size_t) stage].processSample (output);

            return output;
        }

        int getActiveStages() const noexcept { return activeStages; }

    private:
        using Chain = std::array<waives::dsp::Biquad, maxStages>;

        std::vector<Chain> stages;
        std::array<waives::dsp::Coefficients, maxStages> coefficients {};
        int activeStages = 0;
    };
}
