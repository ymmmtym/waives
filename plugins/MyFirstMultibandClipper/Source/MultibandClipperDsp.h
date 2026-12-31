#pragma once

// Three-band clipper: parallel LR4 sections split the input into low, mid and
// high, so each band is band-limited before it is clipped. Only prepare()
// touches the heap.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::multibandclipper
{
    constexpr int numBands = 3;
    constexpr int maxChannels = 2;

    enum Band { low = 0, mid = 1, high = 2 };

    // Two cascaded Butterworth sections give a 24 dB/oct Linkwitz-Riley shape:
    // flat magnitude and a phase that cancels with the other half of the split.
    class Crossover
    {
    public:
        void setCoefficients (const waives::dsp::Coefficients& coefficients) noexcept
        {
            for (auto& stage : stages)
                stage.setCoefficients (coefficients);
        }

        void reset() noexcept
        {
            for (auto& stage : stages)
                stage.reset();
        }

        float processSample (float x) noexcept
        {
            return stages[1].processSample (stages[0].processSample (x));
        }

    private:
        std::array<waives::dsp::Biquad, 2> stages;
    };

    struct Settings
    {
        std::array<float, numBands> drive { 1.0f, 1.0f, 1.0f };     // linear
        std::array<float, numBands> ceiling { 1.0f, 1.0f, 1.0f };   // linear
        float knee = 0.4f;                                          // 0 = hard, 1 = soft
    };

    /** Symmetric soft clipper. The linear part runs up to `ceiling * (1 - knee)`,
        then a tanh knee bends into the ceiling without ever crossing it, so the
        output peak is bounded no matter how hard the band is driven. */
    inline float softClip (float x, float ceiling, float knee) noexcept
    {
        const auto magnitude = std::abs (x);
        const auto linearTop = ceiling * (1.0f - std::clamp (knee, 0.0f, 1.0f));

        if (magnitude <= linearTop)
            return x;

        const auto headroom = ceiling - linearTop;

        if (headroom <= 1.0e-6f)
            return std::copysign (ceiling, x);

        const auto shaped = linearTop + headroom * std::tanh ((magnitude - linearTop) / headroom);
        return std::copysign (shaped, x);
    }

    class Engine
    {
    public:
        void prepare (int numChannels) noexcept
        {
            channels = std::clamp (numChannels, 1, maxChannels);
            reset();
        }

        void reset() noexcept
        {
            for (auto& channel : lowPassLow)
                channel.reset();

            for (auto& channel : lowPassHigh)
                channel.reset();

            for (auto& channel : highPassLow)
                channel.reset();

            for (auto& channel : highPassHigh)
                channel.reset();
        }

        void setCrossovers (double sampleRate, double lowHz, double highHz) noexcept
        {
            constexpr double butterworthQ = 0.70710678118654752;

            const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, lowHz, butterworthQ);
            const auto highPassLowCoefficients = waives::dsp::highPass (sampleRate, lowHz, butterworthQ);
            const auto highLowPass      = waives::dsp::lowPass (sampleRate, highHz, butterworthQ);
            const auto highHighPass     = waives::dsp::highPass (sampleRate, highHz, butterworthQ);

            for (int channel = 0; channel < channels; ++channel)
            {
                lowPassLow[(size_t) channel].setCoefficients (lowCoefficients);
                highPassLow[(size_t) channel].setCoefficients (highPassLowCoefficients);
                lowPassHigh[(size_t) channel].setCoefficients (highLowPass);
                highPassHigh[(size_t) channel].setCoefficients (highHighPass);
            }
        }

        float processSample (int channel, float x, const Settings& settings) noexcept
        {
            const auto index = (size_t) std::clamp (channel, 0, channels - 1);

            const auto lowBand  = lowPassLow[index].processSample (x);
            const auto highBand = highPassHigh[index].processSample (x);
            const auto midBand  = lowPassHigh[index].processSample (highPassLow[index].processSample (x));

            const auto clippedLow  = softClip (lowBand * settings.drive[low], settings.ceiling[low], settings.knee);
            const auto clippedMid  = softClip (midBand * settings.drive[mid], settings.ceiling[mid], settings.knee);
            const auto clippedHigh = softClip (highBand * settings.drive[high], settings.ceiling[high], settings.knee);

            preClipMagnitude[low]  = std::abs (lowBand) * settings.drive[low];
            preClipMagnitude[mid]  = std::abs (midBand) * settings.drive[mid];
            preClipMagnitude[high] = std::abs (highBand) * settings.drive[high];

            return clippedLow + clippedMid + clippedHigh;
        }

        /** Magnitude of the last processed sample in each band after drive and
            before the ceiling, so the editor can show gain reduction. */
        const std::array<float, numBands>& getPreClipMagnitude() const noexcept
        {
            return preClipMagnitude;
        }

    private:
        std::array<Crossover, maxChannels> lowPassLow;
        std::array<Crossover, maxChannels> highPassLow;
        std::array<Crossover, maxChannels> lowPassHigh;
        std::array<Crossover, maxChannels> highPassHigh;
        std::array<float, numBands> preClipMagnitude { 0.0f, 0.0f, 0.0f };
        int channels = 1;
    };
}
