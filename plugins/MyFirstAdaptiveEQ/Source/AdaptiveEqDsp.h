#pragma once

#include "WaivesDsp.h"

#include <array>

namespace waives::adaptiveeq
{
    // Complementary three-band split: a 4th-order Linkwitz-Riley lowpass for the
    // low band, then the high side of that crossover split again into mid and
    // high. Every band comes from its own filter instead of a subtraction:
    // `rest = input - low` still carries almost the full bass, because an IIR
    // lowpass passes the low end at ~0 dB with a large phase shift. The bands
    // sum to an allpass rather than to the input, which is the usual trade for a
    // crossover that actually separates them.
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
            for (auto& band : filters)
                for (auto& channel : band)
                    for (auto& stage : channel)
                        stage.reset();
        }

        void setCrossovers (double lowHz, double highHz) noexcept
        {
            const std::array<std::array<float, 5>, 4> coefficientSets {
                waives::dsp::lowPass (sampleRate, lowHz, butterworthQ),
                waives::dsp::highPass (sampleRate, lowHz, butterworthQ),
                waives::dsp::lowPass (sampleRate, highHz, butterworthQ),
                waives::dsp::highPass (sampleRate, highHz, butterworthQ)
            };

            for (size_t band = 0; band < filters.size(); ++band)
                for (auto& channel : filters[band])
                    for (auto& stage : channel)
                        stage.setCoefficients (coefficientSets[band]);
        }

        void processSample (int channel, float input,
                            float& low, float& mid, float& high) noexcept
        {
            const auto index = (size_t) (channel == 1 ? 1 : 0);

            low = cascade (filters[0][index], input);

            const auto rest = cascade (filters[1][index], input);
            mid  = cascade (filters[2][index], rest);
            high = cascade (filters[3][index], rest);
        }

    private:
        // Two cascaded Butterworth sections per band, i.e. a 4th-order
        // Linkwitz-Riley edge.
        static constexpr size_t stagesPerBand = 2;

        static float cascade (std::array<waives::dsp::Biquad, stagesPerBand>& stages,
                              float input) noexcept
        {
            for (auto& stage : stages)
                input = stage.processSample (input);

            return input;
        }

        static constexpr double butterworthQ = 0.7071067811865476;

        // [band][channel][stage]: low, high side of the low crossover, mid, high.
        std::array<std::array<std::array<waives::dsp::Biquad, stagesPerBand>, 2>, 4> filters;

        double sampleRate = 48000.0;
    };
}
