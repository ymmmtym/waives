#pragma once

// Automatic resonance suppressor: a fixed bank of band-pass detectors finds the
// bands that stick out above the spectral average, and one bell cut per band is
// pulled down by however much it sticks out. Both banks are fixed size, so the
// audio thread only ever rewrites coefficients.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::resonance
{
    inline constexpr int numBands = 10;

    // The detector needs a short window to see a peak, the cut needs a longer
    // one so it does not flutter between two neighbouring bands.
    inline constexpr double detectorAttackSeconds  = 0.002;
    inline constexpr double detectorReleaseSeconds = 0.020;

    class Suppressor
    {
    public:
        void prepare (double newSampleRate, int newNumChannels) noexcept
        {
            sampleRate = std::max (1.0, newSampleRate);
            numChannels = std::clamp (newNumChannels, 1, maxChannels);

            attackCoefficient  = 1.0 - std::exp (-1.0 / (detectorAttackSeconds * sampleRate));
            releaseCoefficient = 1.0 - std::exp (-1.0 / (detectorReleaseSeconds * sampleRate));

            const auto first = 120.0;
            const auto last  = 8000.0;

            for (int band = 0; band < numBands; ++band)
            {
                const auto position = (double) band / (double) (numBands - 1);
                centreFrequency[band] = (float) (first * std::pow (last / first, position));

                detectorCoefficients[band] = waives::dsp::bandPass (sampleRate, centreFrequency[band], 2.0);
                bellCoefficients[band] = waives::dsp::identity();

                detectors[(size_t) band].setCoefficients (detectorCoefficients[(size_t) band]);

                for (auto& channel : filters)
                    channel[(size_t) band].setCoefficients (bellCoefficients[(size_t) band]);
            }

            reset();
        }

        void reset() noexcept
        {
            for (auto& band : detectors)
                band.reset();

            for (auto& channel : filters)
                for (auto& band : channel)
                    band.reset();

            for (auto& value : envelopes)
                value = 0.0f;

            for (auto& value : reductionDb)
                value = 0.0f;

            for (auto& value : appliedDb)
                value = 0.0f;

            samplesUntilRetune = 0;
        }

        /** amount is 0..1, depth and sensitivity are in dB, speed is 0..1. */
        void setParameters (float amount, float depth, float sensitivity, float speed) noexcept
        {
            amount01 = std::clamp (amount, 0.0f, 1.0f);
            maxReductionDb = std::clamp (depth, 0.0f, 24.0f);
            sensitivityDb = std::clamp (sensitivity, 0.0f, 24.0f);

            // Speed only moves the release: the attack has to stay fast enough
            // to catch a resonance before it is heard.
            const auto releaseMs = 20.0 + (1.0 - (double) std::clamp (speed, 0.0f, 1.0f)) * 380.0;
            releaseCoefficient = 1.0 - std::exp (-1.0 / (releaseMs * 0.001 * sampleRate));
        }

        bool isActive() const noexcept { return amount01 > 0.0f && maxReductionDb > 0.0f; }

        float getReductionDb (int band) const noexcept
        {
            return reductionDb[(size_t) std::clamp (band, 0, numBands - 1)];
        }

        float getMaxReductionDb() const noexcept
        {
            float maximum = 0.0f;

            for (const auto value : reductionDb)
                maximum = std::max (maximum, value);

            return maximum;
        }

        /** In place on a block of interleaved-by-channel pointers. */
        void processSample (float* const* channels, int channelCount) noexcept
        {
            if (! isActive())
            {
                // Identity path: leave the samples untouched and drop the filter
                // state so a later engagement starts from silence.
                for (auto& channel : filters)
                    for (auto& band : channel)
                        band.reset();

                for (auto& value : envelopes)
                    value = 0.0f;

                for (auto& value : reductionDb)
                    value = 0.0f;

                for (auto& value : appliedDb)
                    value = 0.0f;

                return;
            }

            float mono = channels[0][0];

            if (channelCount > 1)
                mono = 0.5f * (channels[0][0] + channels[1][0]);

            updateDetectors (mono);

            if (samplesUntilRetune-- <= 0)
            {
                retune();
                samplesUntilRetune = retuneInterval;
            }

            for (int channel = 0; channel < std::min (channelCount, numChannels); ++channel)
            {
                auto value = channels[channel][0];

                for (auto& band : filters[(size_t) channel])
                    value = band.processSample (value);

                channels[channel][0] = value;
            }
        }

    private:
        void updateDetectors (float mono) noexcept
        {
            for (int band = 0; band < numBands; ++band)
            {
                const auto value = std::abs (detectors[(size_t) band].processSample (mono));
                auto& envelope = envelopes[(size_t) band];

                const auto coefficient = value > envelope ? attackCoefficient : releaseCoefficient;
                envelope += (value - envelope) * (float) coefficient;
            }
        }

        void retune() noexcept
        {
            std::array<float, numBands> levels {};
            float average = 0.0f;

            for (int band = 0; band < numBands; ++band)
            {
                levels[(size_t) band] = 20.0f * std::log10 (envelopes[(size_t) band] + 1.0e-7f);
                average += levels[(size_t) band];
            }

            average /= (float) numBands;

            for (int band = 0; band < numBands; ++band)
            {
                const auto excess = levels[(size_t) band] - average;
                const auto target = std::clamp (amount01 * (excess - sensitivityDb),
                                                0.0f, maxReductionDb);

                auto& applied = appliedDb[(size_t) band];
                const auto coefficient = target > applied ? attackCoefficient : releaseCoefficient;
                applied += (target - applied) * (float) coefficient;
                reductionDb[(size_t) band] = applied;

                const auto gain = -applied;

                if (std::abs (gain - lastBellGainDb[(size_t) band]) > 0.01f)
                {
                    lastBellGainDb[(size_t) band] = gain;
                    bellCoefficients[(size_t) band] = waives::dsp::bell (
                        sampleRate, centreFrequency[(size_t) band], gain, bellQ);

                    for (auto& channel : filters)
                        channel[(size_t) band].setCoefficients (bellCoefficients[(size_t) band]);

                    if (gain > -0.01f)
                        for (auto& channel : filters)
                            channel[(size_t) band].reset();
                }
            }
        }

        static constexpr int maxChannels = 2;
        static constexpr int retuneInterval = 32;
        static constexpr double bellQ = 2.0;

        double sampleRate = 48000.0;
        int numChannels = 2;

        float amount01 = 0.0f;
        float maxReductionDb = 0.0f;
        float sensitivityDb = 0.0f;

        double attackCoefficient = 0.01;
        double releaseCoefficient = 0.001;

        std::array<float, numBands> centreFrequency {};
        std::array<waives::dsp::Coefficients, numBands> detectorCoefficients {};
        std::array<waives::dsp::Coefficients, numBands> bellCoefficients {};
        std::array<float, numBands> lastBellGainDb {};

        std::array<waives::dsp::Biquad, numBands> detectors {};
        std::array<std::array<waives::dsp::Biquad, numBands>, maxChannels> filters {};

        std::array<float, numBands> envelopes {};
        std::array<float, numBands> appliedDb {};
        std::array<float, numBands> reductionDb {};

        int samplesUntilRetune = 0;
    };
}
