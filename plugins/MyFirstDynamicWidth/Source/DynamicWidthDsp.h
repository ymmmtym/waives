#pragma once

// Side-chain envelope follower for the dynamic width. It is deliberately a
// plain one-pole peak follower: the width itself is smoothed by a
// juce::SmoothedValue, so the follower only has to track the side level without
// allocating or branching per sample beyond the attack/release choice.

#include <algorithm>
#include <cmath>

namespace waives::dynamicwidth
{
    class EnvelopeFollower
    {
    public:
        /** One-pole smoothing towards the rectified input. A shorter attack
            makes the width react to transients; the release sets how quickly it
            relaxes back to the wide setting. */
        void setTimes (double sampleRate, double attackMs, double releaseMs) noexcept
        {
            attackCoefficient  = coefficientFor (sampleRate, attackMs);
            releaseCoefficient = coefficientFor (sampleRate, releaseMs);
        }

        void reset() noexcept { value = 0.0f; }

        float processSample (float input) noexcept
        {
            const auto rectified = std::abs (input);
            const auto coefficient = rectified > value ? attackCoefficient : releaseCoefficient;

            value = rectified + coefficient * (value - rectified);
            return value;
        }

        float getValue() const noexcept { return value; }

    private:
        static float coefficientFor (double sampleRate, double milliseconds) noexcept
        {
            const auto seconds = std::max (1.0e-4, milliseconds * 1.0e-3);
            const auto rate = std::max (1.0, sampleRate);

            return (float) std::exp (-1.0 / (seconds * rate));
        }

        float attackCoefficient  = 0.0f;
        float releaseCoefficient = 0.0f;
        float value = 0.0f;
    };
}
