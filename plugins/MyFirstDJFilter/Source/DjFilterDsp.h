#pragma once

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::djfilter
{
    // Bipolar sweep: negative closes a low-pass, positive opens a high-pass.
    // Both ends are exponential, so the same amount of knob travel moves the
    // corner by roughly the same number of octaves.
    inline double cutoffForSweep (double sweep) noexcept
    {
        const auto amount = std::clamp (std::abs (sweep), 0.0, 1.0);

        if (sweep < 0.0)
            return 20000.0 * std::pow (30.0 / 20000.0, amount);

        return 20.0 * std::pow (8000.0 / 20.0, amount);
    }

    // Gain at the corner, relative to flat. Both slopes end up at the same
    // boost, so the resonance knob reads the same whichever one is selected,
    // and +14 dB at the top stays musical instead of self-oscillating.
    inline double resonanceGain (double resonance) noexcept
    {
        return 1.0 + 4.0 * std::clamp (resonance, 0.0, 1.0);
    }

    // One or two cascaded biquads per channel. A sweep of 0 is replaced by the
    // identity so the plugin is bit-exact when the filter is parked in the
    // middle of its travel.
    class Filter
    {
    public:
        static constexpr int numStages   = 2;
        static constexpr int maxChannels = 2;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
            identity = true;
            reset();
            setCoefficients (waives::dsp::identity(), waives::dsp::identity());
        }

        void reset() noexcept
        {
            for (auto& perChannel : stages)
                for (auto& stage : perChannel)
                    stage.reset();
        }

        void setParameters (double sweep, double resonance, bool steep) noexcept
        {
            if (std::abs (sweep) < 0.001)
            {
                // The identity skips the recursion, so stale state can never
                // leak into the next audible sweep.
                if (! identity)
                {
                    reset();
                    identity = true;
                }

                setCoefficients (waives::dsp::identity(), waives::dsp::identity());
                return;
            }

            identity = false;

            const auto cutoff = cutoffForSweep (sweep);
            const auto gain = resonanceGain (resonance);
            const auto spread = std::sqrt (gain);

            const auto stage = [this, sweep, cutoff] (double stageQ)
            {
                return sweep < 0.0 ? waives::dsp::lowPass (sampleRate, cutoff, stageQ)
                                   : waives::dsp::highPass (sampleRate, cutoff, stageQ);
            };

            // Butterworth Qs at 0 % resonance. Splitting the boost across the
            // two stages keeps their product, and therefore the corner gain,
            // equal to the single-stage case.
            if (steep)
                setCoefficients (stage (0.5412 * spread), stage (1.3066 * spread));
            else
                setCoefficients (stage (0.7071 * gain), waives::dsp::identity());
        }

        float processSample (int channel, float x) noexcept
        {
            const auto index = channel < maxChannels ? channel : maxChannels - 1;
            auto y = x;

            for (auto& stage : stages[index])
                y = stage.processSample (y);

            return y;
        }

    private:
        void setCoefficients (const waives::dsp::Coefficients& first,
                              const waives::dsp::Coefficients& second) noexcept
        {
            for (auto& perChannel : stages)
            {
                perChannel[0].setCoefficients (first);
                perChannel[1].setCoefficients (second);
            }
        }

        std::array<std::array<waives::dsp::Biquad, numStages>, maxChannels> stages;
        double sampleRate = 48000.0;
        bool identity = true;
    };
}
