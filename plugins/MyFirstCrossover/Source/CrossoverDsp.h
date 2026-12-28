#pragma once

// Three-band Linkwitz-Riley (4th order) splitter. LR4 is two cascaded
// Butterworth sections per side, which is the lowest order whose low-pass and
// high-pass halves sum back to an all-pass: the three bands recombine with a
// flat magnitude response, so the bands can be summed again without a hole at
// the crossover.

#include "WaivesDsp.h"

#include <vector>

namespace waives::crossover
{
    namespace detail
    {
        // Butterworth Q: the LR4 halves must be maximally flat on their own.
        constexpr double butterworthQ = 0.7071067811865476;
    }

    struct LinkwitzRiley
    {
        void setLowPass (double sampleRate, double frequency) noexcept
        {
            const auto coefficients = dsp::lowPass (sampleRate, frequency, detail::butterworthQ);
            sections[0].setCoefficients (coefficients);
            sections[1].setCoefficients (coefficients);
        }

        void setHighPass (double sampleRate, double frequency) noexcept
        {
            const auto coefficients = dsp::highPass (sampleRate, frequency, detail::butterworthQ);
            sections[0].setCoefficients (coefficients);
            sections[1].setCoefficients (coefficients);
        }

        void reset() noexcept
        {
            sections[0].reset();
            sections[1].reset();
        }

        float processSample (float x) noexcept
        {
            return sections[1].processSample (sections[0].processSample (x));
        }

        std::array<dsp::Biquad, 2> sections;
    };

    class ThreeBandSplitter
    {
    public:
        void prepare (int numChannels)
        {
            channels.assign ((size_t) std::max (1, numChannels), Channel {});
        }

        void reset() noexcept
        {
            for (auto& channel : channels)
            {
                channel.lowSplit.reset();
                channel.highSplit.reset();
                channel.midSplit.reset();
                channel.highBandSplit.reset();
            }
        }

        // Both corners must move together: retuning only one half would break
        // the phase relationship that makes the sum flat.
        void setCrossover (double sampleRate, double lowMid, double midHigh) noexcept
        {
            const auto clampedMidHigh = std::max (midHigh, lowMid * 1.05);

            for (auto& channel : channels)
            {
                channel.lowSplit.setLowPass (sampleRate, lowMid);
                channel.highSplit.setHighPass (sampleRate, lowMid);
                channel.midSplit.setLowPass (sampleRate, clampedMidHigh);
                channel.highBandSplit.setHighPass (sampleRate, clampedMidHigh);
            }
        }

        void processSample (int channelIndex, float x,
                            float& low, float& mid, float& high) noexcept
        {
            if (channelIndex < 0 || channelIndex >= (int) channels.size())
            {
                low = mid = high = 0.0f;
                return;
            }

            auto& channel = channels[(size_t) channelIndex];

            low = channel.lowSplit.processSample (x);

            // The high half is split once and shared, so mid + high still adds
            // up to the all-pass that pairs with the low half.
            const auto upper = channel.highSplit.processSample (x);

            mid = channel.midSplit.processSample (upper);
            high = channel.highBandSplit.processSample (upper);
        }

    private:
        struct Channel
        {
            LinkwitzRiley lowSplit, highSplit, midSplit, highBandSplit;
        };

        std::vector<Channel> channels;
    };
}
