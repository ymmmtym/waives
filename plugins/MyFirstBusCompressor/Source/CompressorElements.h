#pragma once

// Gain computer and level detector for the bus compressor. Both are plain
// arithmetic so they can be driven per sample from the audio thread.

#include <algorithm>
#include <cmath>

namespace waives::compressor
{
    inline float gainToDecibels (float gain, float minimumDecibels) noexcept
    {
        return gain > 0.0f ? 20.0f * std::log10 (gain) : minimumDecibels;
    }

    inline float decibelsToGain (float decibels) noexcept
    {
        return std::pow (10.0f, decibels * 0.05f);
    }

    // Soft-knee gain computer. `levelDb` is the detector level, the result is
    // the reduction in dB, never negative.
    inline float gainReductionDb (float levelDb, float thresholdDb, float ratio,
                                  float kneeDb) noexcept
    {
        const auto slope = 1.0f - 1.0f / std::max (1.0f, ratio);
        const auto over = levelDb - thresholdDb;
        const auto halfKnee = 0.5f * std::max (0.0f, kneeDb);

        // Inside the knee the curve is quadratic, so the reduction starts at
        // zero at the knee edge and joins the straight line in the middle.
        if (halfKnee > 0.0f && over > -halfKnee && over < halfKnee)
        {
            const auto shifted = over + halfKnee;
            return slope * shifted * shifted / (4.0f * halfKnee);
        }

        return over > 0.0f ? slope * over : 0.0f;
    }

    // Peak follower with separate attack and release, operating in the dB
    // domain. Working in dB is what makes attack and release mean the same
    // thing at every level, and it keeps the applied gain a smooth ramp.
    class PeakDetector
    {
    public:
        void prepare (double sampleRate, double attackMilliseconds,
                      double releaseMilliseconds) noexcept
        {
            setTimes (sampleRate, attackMilliseconds, releaseMilliseconds);
            reset();
        }

        // Retuning without reset() keeps the current envelope, so a knob move
        // does not make the detector jump back to silence.
        void setTimes (double sampleRate, double attackMilliseconds,
                       double releaseMilliseconds) noexcept
        {
            attackCoefficient  = coefficientFor (sampleRate, attackMilliseconds);
            releaseCoefficient = coefficientFor (sampleRate, releaseMilliseconds);
        }

        void reset() noexcept { levelDb = minimumLevelDb; }

        float processMagnitude (float magnitude) noexcept
        {
            const auto magnitudeDb = gainToDecibels (magnitude, minimumLevelDb);
            const auto coefficient = magnitudeDb > levelDb ? attackCoefficient : releaseCoefficient;

            levelDb = coefficient * levelDb + (1.0f - coefficient) * magnitudeDb;

            return levelDb;
        }

        float getLevelDb() const noexcept { return levelDb; }

    private:
        static constexpr float minimumLevelDb = -100.0f;

        // One-pole time constant: after `milliseconds` the follower has moved
        // about 63 % of the way to a step.
        static float coefficientFor (double sampleRate, double milliseconds) noexcept
        {
            const auto samples = std::max (1.0, sampleRate * milliseconds * 0.001);

            return (float) std::exp (-1.0 / samples);
        }

        float attackCoefficient = 0.0f;
        float releaseCoefficient = 0.0f;
        float levelDb = minimumLevelDb;
    };
}
