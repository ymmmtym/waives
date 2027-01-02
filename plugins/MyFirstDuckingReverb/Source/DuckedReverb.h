#pragma once

// A small Schroeder reverb (four damped feedback combs into two allpasses per
// channel) plus the envelope follower that ducks its wet path. prepare() is the
// only place that allocates, so processSample() is safe to call from the audio
// thread.

#include "WaivesDsp.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace waives::reverb
{
    // One feedback comb whose tail is darkened by a one-pole lowpass inside the
    // loop: an undamped comb rings like a metal pipe, the filter makes it a room.
    class DampedComb
    {
    public:
        void prepare (int lengthInSamples)
        {
            buffer.assign ((size_t) std::max (1, lengthInSamples), 0.0f);
            writeIndex = 0;
            damped = 0.0f;
        }

        void reset() noexcept
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            writeIndex = 0;
            damped = 0.0f;
        }

        int getLength() const noexcept { return (int) buffer.size(); }

        float processSample (float input, float feedback, float damping) noexcept
        {
            const auto delayed = buffer[(size_t) writeIndex];

            damped += damping * (delayed - damped);

            buffer[(size_t) writeIndex] = std::clamp (input + damped * feedback, -8.0f, 8.0f);

            if (++writeIndex >= (int) buffer.size())
                writeIndex = 0;

            return delayed;
        }

    private:
        std::vector<float> buffer;
        int writeIndex = 0;
        float damped = 0.0f;
    };

    // Schroeder allpass: flat magnitude, so it spreads the echoes out in time
    // without colouring them.
    class Diffuser
    {
    public:
        void prepare (int lengthInSamples)
        {
            buffer.assign ((size_t) std::max (1, lengthInSamples), 0.0f);
            writeIndex = 0;
        }

        void reset() noexcept
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            writeIndex = 0;
        }

        float processSample (float input, float feedback) noexcept
        {
            const auto delayed = buffer[(size_t) writeIndex];
            const auto output = delayed - input;

            buffer[(size_t) writeIndex] = std::clamp (input + delayed * feedback, -8.0f, 8.0f);

            if (++writeIndex >= (int) buffer.size())
                writeIndex = 0;

            return output;
        }

    private:
        std::vector<float> buffer;
        int writeIndex = 0;
    };

    class DuckedReverb
    {
    public:
        static constexpr int numCombs = 4;
        static constexpr int numDiffusers = 2;

        void prepare (double sampleRate, int numChannels)
        {
            channels = std::clamp (numChannels, 1, 2);
            sampleRateHz = sampleRate > 0.0 ? sampleRate : 44100.0;

            // Classic 44.1 kHz tunings; the right channel is offset so the two
            // sides never ring in lockstep.
            const auto scale = sampleRateHz / 44100.0;

            static constexpr int combTuning[numCombs] { 1557, 1617, 1491, 1422 };
            static constexpr int diffuserTuning[numDiffusers] { 225, 556 };
            constexpr int stereoSpread = 23;

            for (int channel = 0; channel < channels; ++channel)
            {
                for (int comb = 0; comb < numCombs; ++comb)
                {
                    const auto length = (int) std::lround ((double) (combTuning[comb]
                                                                     + channel * stereoSpread) * scale);
                    combs[channel][comb].prepare (length);
                }

                for (int diffuser = 0; diffuser < numDiffusers; ++diffuser)
                {
                    const auto length = (int) std::lround ((double) (diffuserTuning[diffuser]
                                                                     + channel * stereoSpread) * scale);
                    diffusers[channel][diffuser].prepare (length);
                }
            }

            setDecay (decay, dampingCoefficient);
        }

        void reset() noexcept
        {
            for (int channel = 0; channel < channels; ++channel)
            {
                for (auto& comb : combs[channel])
                    comb.reset();

                for (auto& diffuser : diffusers[channel])
                    diffuser.reset();
            }
        }

        /** decaySeconds is the RT60 every comb is tuned to, damping is the
            one-pole coefficient of the lowpass in the feedback path
            (0 = bright, 1 = silent tail). */
        void setDecay (float decaySeconds, float damping) noexcept
        {
            decay = std::max (0.05f, decaySeconds);
            dampingCoefficient = std::clamp (damping, 0.0f, 0.95f);

            // g = 10 ^ (-3 * delay / RT60) makes every comb reach -60 dB after
            // the same time, so Size means what it says whatever the length is.
            for (int comb = 0; comb < numCombs; ++comb)
            {
                const auto delaySamples = (float) combs[0][comb].getLength();
                feedback[comb] = std::clamp (std::pow (10.0f, -3.0f * delaySamples
                                                               / (decay * (float) sampleRateHz)),
                                             0.0f, 0.96f);
            }
        }

        float processSample (int channel, float input) noexcept
        {
            const auto index = std::clamp (channel, 0, channels - 1);

            // Scaling the drive keeps the steady-state level near unity: a comb
            // with feedback g has a DC gain of 1 / (1 - g), so without this a
            // long Size would add tens of dB of low end.
            const auto driven = input * driveGain;

            auto sum = 0.0f;

            for (int comb = 0; comb < numCombs; ++comb)
                sum += combs[index][comb].processSample (driven, feedback[comb], dampingCoefficient);

            sum *= 1.0f / (float) numCombs;

            for (auto& diffuser : diffusers[index])
                sum = diffuser.processSample (sum, diffuserFeedback);

            return sum;
        }

    private:
        static constexpr float driveGain = 0.35f;
        static constexpr float diffuserFeedback = 0.5f;

        DampedComb combs[2][numCombs];
        Diffuser diffusers[2][numDiffusers];
        float feedback[numCombs] { 0.7f, 0.7f, 0.7f, 0.7f };
        float decay = 1.5f;
        float dampingCoefficient = 0.4f;
        double sampleRateHz = 44100.0;
        int channels = 2;
    };

    // Peak follower driving the duck: fast to grab an attack, slow to release,
    // so the wet path returns without pumping on every transient.
    class EnvelopeFollower
    {
    public:
        void prepare (double sampleRate, double attackSeconds, double releaseSeconds) noexcept
        {
            attackCoefficient = 1.0 - std::exp (-1.0 / (std::max (1.0e-4, attackSeconds)
                                                       * std::max (1.0, sampleRate)));
            setReleaseSeconds (releaseSeconds, sampleRate);
            level = 0.0f;
        }

        void reset() noexcept { level = 0.0f; }

        void setReleaseSeconds (double releaseSeconds, double sampleRate) noexcept
        {
            releaseCoefficient = 1.0 - std::exp (-1.0 / (std::max (1.0e-4, releaseSeconds)
                                                         * std::max (1.0, sampleRate)));
        }

        float processSample (float input) noexcept
        {
            const auto magnitude = std::abs (input);
            const auto coefficient = magnitude > level ? attackCoefficient : releaseCoefficient;

            level += (float) coefficient * (magnitude - level);

            return level;
        }

        float getLevel() const noexcept { return level; }

    private:
        double attackCoefficient = 0.01;
        double releaseCoefficient = 0.001;
        float level = 0.0f;
    };
}
