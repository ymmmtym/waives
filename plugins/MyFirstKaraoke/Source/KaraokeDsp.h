#pragma once

// Band-limited centre extraction for the karaoke processor. The mono sum is
// filtered by a Linkwitz-Riley high-pass followed by a Linkwitz-Riley low-pass
// (24 dB/oct each), so the pass band is flat and the rejected bands roll off
// without a resonant peak. Both channels share the same estimate, which is what
// makes the correlated (centre-panned) content cancel cleanly.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::karaoke
{
    class CentreBand
    {
    public:
        static constexpr int sectionsPerSide = 2;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            lastLow = -1.0;
            lastHigh = -1.0;
            reset();
        }

        void reset() noexcept
        {
            for (auto& section : highPass)
                section.reset();

            for (auto& section : lowPass)
                section.reset();
        }

        void setParameters (double lowHz, double highHz) noexcept
        {
            const auto nyquistLimit = sampleRate * 0.49;
            const auto low = std::clamp (lowHz, 10.0, nyquistLimit * 0.5);
            const auto high = std::clamp (highHz, low * 1.05, nyquistLimit);

            if (std::abs (low - lastLow) < 0.01 && std::abs (high - lastHigh) < 0.01)
                return;

            lastLow = low;
            lastHigh = high;

            // Linkwitz-Riley 4th order: a squared Butterworth, so each Q appears
            // twice.
            static constexpr double qs[sectionsPerSide] = { 0.54119610, 1.30656296 };

            for (int section = 0; section < sectionsPerSide; ++section)
            {
                highPass[(size_t) section].setCoefficients (
                    waives::dsp::highPass (sampleRate, low, qs[section]));
                lowPass[(size_t) section].setCoefficients (
                    waives::dsp::lowPass (sampleRate, high, qs[section]));
            }
        }

        float processSample (float mid) noexcept
        {
            for (auto& section : highPass)
                mid = section.processSample (mid);

            for (auto& section : lowPass)
                mid = section.processSample (mid);

            return mid;
        }

    private:
        std::array<waives::dsp::Biquad, sectionsPerSide> highPass;
        std::array<waives::dsp::Biquad, sectionsPerSide> lowPass;

        double sampleRate = 48000.0;
        double lastLow = -1.0;
        double lastHigh = -1.0;
    };
}
