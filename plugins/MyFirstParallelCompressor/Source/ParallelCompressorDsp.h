#pragma once

// The two halves of the parallel compressor, kept apart from the processor so
// the static curve can be reasoned about (and tested) on its own: a gain
// computer with soft-knee ballistics, and the wet path (high pass + crush).

#include "WaivesDsp.h"

#include <cmath>

namespace waives::parallel
{
    // One-pole coefficient that reaches 1 - 1/e after `milliseconds`.
    inline float onePoleCoefficient (double sampleRate, float milliseconds) noexcept
    {
        const auto seconds = (double) std::max (0.01f, milliseconds) * 0.001;

        return (float) (1.0 - std::exp (-1.0 / (seconds * std::max (1.0, sampleRate))));
    }

    /** The static curve, in dB. Returns the gain to apply (<= 0). */
    inline float staticCurveDb (float levelDb, float thresholdDb, float ratio, float kneeDb) noexcept
    {
        const auto over = levelDb - thresholdDb;
        const auto slope = 1.0f - 1.0f / std::max (1.0f, ratio);
        const auto knee = std::max (0.0f, kneeDb);

        // Below the knee the signal passes untouched. Inside the knee the
        // quadratic keeps the slope continuous at both ends, so the curve bends
        // into compression instead of cornering.
        if (over <= -0.5f * knee)
            return 0.0f;

        if (knee > 0.0f && over < 0.5f * knee)
        {
            const auto shifted = over + 0.5f * knee;
            return -slope * shifted * shifted / (2.0f * knee);
        }

        return -slope * over;
    }

    /** Stereo-linked peak detector feeding the static curve, with the gain
        reduction smoothed in dB by separate attack and release times. */
    class GainComputer
    {
    public:
        void prepare (double sampleRate) noexcept
        {
            sampleRateHz = std::max (1.0, sampleRate);
            reset();
        }

        void reset() noexcept
        {
            smoothedReductionDb = 0.0f;
        }

        void setBallistics (float attackMs, float releaseMs) noexcept
        {
            attackCoefficient  = onePoleCoefficient (sampleRateHz, attackMs);
            releaseCoefficient = onePoleCoefficient (sampleRateHz, releaseMs);
        }

        /** levelLinear is the linked peak of the block's current sample. */
        float processGain (float levelLinear, float thresholdDb, float ratio, float kneeDb) noexcept
        {
            const auto levelDb = juce::Decibels::gainToDecibels (levelLinear, -100.0f);
            const auto targetReductionDb = -staticCurveDb (levelDb, thresholdDb, ratio, kneeDb);

            // Gain reduction grows with the attack coefficient and falls with
            // the release one, so a transient is caught before it passes.
            const auto coefficient = targetReductionDb > smoothedReductionDb
                                         ? attackCoefficient
                                         : releaseCoefficient;

            smoothedReductionDb += coefficient * (targetReductionDb - smoothedReductionDb);

            const auto gain = juce::Decibels::decibelsToGain (-smoothedReductionDb);
            return gain;
        }

        float getGainReductionDb() const noexcept { return smoothedReductionDb; }

    private:
        double sampleRateHz = 48000.0;
        float attackCoefficient = 0.5f;
        float releaseCoefficient = 0.001f;
        float smoothedReductionDb = 0.0f;
    };

    /** Everything the compressed leg goes through: a high pass so the low end
        stays out of the squashing, then a tanh crush whose dry/wet blend keeps
        amount = 0 an exact identity. */
    class WetPath
    {
    public:
        void prepare (double sampleRate, int numChannels) noexcept
        {
            channels = std::clamp (numChannels, 1, 2);
            sampleRateHz = std::max (1.0, sampleRate);
            setHighPass (highPassHz);
            reset();
        }

        void reset() noexcept
        {
            for (auto& filter : filters)
                filter.reset();
        }

        void setHighPass (float hertz) noexcept
        {
            highPassHz = hertz;
            const auto coefficients = waives::dsp::highPass (sampleRateHz, (double) hertz,
                                                            juce::MathConstants<double>::sqrt2 * 0.5);
            for (auto& filter : filters)
                filter.setCoefficients (coefficients);
        }

        float getHighPass() const noexcept { return highPassHz; }

        void setCrush (float amount) noexcept
        {
            crushAmount = std::clamp (amount, 0.0f, 1.0f);
            drive = 1.0f + 6.0f * crushAmount;
            inverseDrive = 1.0f / drive;
        }

        float processSample (int channel, float input) noexcept
        {
            const auto index = std::clamp (channel, 0, channels - 1);
            const auto filtered = filters[(size_t) index].processSample (input);

            if (crushAmount <= 0.0f)
                return filtered;

            // Blending the shaped sample against the clean one means crush = 0
            // is bit-exact while any amount stays continuous from there.
            const auto shaped = std::tanh (drive * filtered) * inverseDrive;
            return filtered + crushAmount * (shaped - filtered);
        }

    private:
        std::array<waives::dsp::Biquad, 2> filters;
        double sampleRateHz = 48000.0;
        int channels = 2;
        float highPassHz = 120.0f;
        float crushAmount = 0.0f;
        float drive = 1.0f;
        float inverseDrive = 1.0f;
    };
}
