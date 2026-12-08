#pragma once

// Three-band Linkwitz-Riley split and the per-band gate that follows it. The
// split is two cascaded Butterworth sections (LR4) at each corner, so adjacent
// bands sum to an all-pass and opening every gate leaves the level alone.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::mbgate
{
    inline constexpr int numBands = 3;

    enum Band
    {
        lowBand = 0,
        midBand = 1,
        highBand = 2
    };

    class Split
    {
    public:
        static constexpr int maxChannels = 2;
        static constexpr int numStages   = 2;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            lastFrequency = -1.0;
            reset();
        }

        void reset() noexcept
        {
            for (auto& chain : sections)
                for (auto& section : chain)
                {
                    section.low.reset();
                    section.high.reset();
                }
        }

        /** Retuning keeps the filter state, so a knob move does not click. */
        void setFrequency (double frequencyHz) noexcept
        {
            if (std::abs (frequencyHz - lastFrequency) < 0.01)
                return;

            // A large jump (a preset load, or automation stepping) would leave
            // the old coefficients' state ringing at the wrong frequency and
            // overshoot several times over. Small moves keep the state so a
            // knob sweep does not click.
            if (lastFrequency > 0.0
                && (frequencyHz > lastFrequency * 1.25 || frequencyHz < lastFrequency * 0.8))
                reset();

            lastFrequency = frequencyHz;

            for (auto& chain : sections)
                for (auto& section : chain)
                {
                    section.low.setCoefficients (
                        waives::dsp::lowPass (sampleRate, frequencyHz, 0.70710678));
                    section.high.setCoefficients (
                        waives::dsp::highPass (sampleRate, frequencyHz, 0.70710678));
                }
        }

        void processSample (int channel, float input, float& low, float& high) noexcept
        {
            auto& chain = sections[(size_t) std::clamp (channel, 0, maxChannels - 1)];

            auto lowValue  = input;
            auto highValue = input;

            for (auto& section : chain)
            {
                lowValue  = section.low.processSample (lowValue);
                highValue = section.high.processSample (highValue);
            }

            low  = lowValue;
            high = highValue;
        }

    private:
        struct Section
        {
            waives::dsp::Biquad low;
            waives::dsp::Biquad high;
        };

        std::array<std::array<Section, numStages>, maxChannels> sections;

        double sampleRate = 48000.0;
        double lastFrequency = -1.0;
    };

    class Crossover
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            lowSplit.prepare (newSampleRate);
            highSplit.prepare (newSampleRate);
        }

        void reset() noexcept
        {
            lowSplit.reset();
            highSplit.reset();
        }

        void setSplits (double lowHz, double highHz) noexcept
        {
            lowSplit.setFrequency (lowHz);
            highSplit.setFrequency (highHz);
        }

        void processSample (int channel, float input, float& low, float& mid, float& high) noexcept
        {
            float rest = 0.0f;
            lowSplit.processSample (channel, input, low, rest);
            highSplit.processSample (channel, rest, mid, high);
        }

    private:
        Split lowSplit;
        Split highSplit;
    };

    // Stereo-linked peak gate. The gain moves in decibels, so the attenuation
    // range is what the release time is applied to, and a closed gate cannot
    // chirp while it fades out.
    class BandGate
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            reset();
        }

        void reset() noexcept
        {
            envelope = 0.0f;
            gainDb = 0.0f;
            open = false;
        }

        void setTimes (double attackMs, double releaseMs) noexcept
        {
            attackCoefficient  = coefficientFor (attackMs);
            releaseCoefficient = coefficientFor (releaseMs);
        }

        float processSample (float detector, float thresholdDb, float rangeDb) noexcept
        {
            const auto magnitude = std::abs (detector);

            // Instant rise, release-shaped fall: the detector must catch a
            // transient before the gate decides to close on it.
            envelope = magnitude > envelope ? magnitude
                                            : envelope + (magnitude - envelope) * releaseCoefficient;

            const auto envelopeDb = envelope > 1.0e-6f
                                        ? 20.0f * std::log10 (envelope)
                                        : -120.0f;

            if (envelopeDb >= thresholdDb)
                open = true;
            else if (envelopeDb < thresholdDb - hysteresisDb)
                open = false;

            const auto targetDb = open ? 0.0f : -rangeDb;
            const auto coefficient = targetDb > gainDb ? attackCoefficient : releaseCoefficient;

            gainDb += (targetDb - gainDb) * coefficient;

            return std::pow (10.0f, gainDb / 20.0f);
        }

        float getGainDb() const noexcept { return gainDb; }
        bool isOpen() const noexcept { return open; }

    private:
        float coefficientFor (double timeMs) const noexcept
        {
            const auto seconds = std::max (0.00005, timeMs * 0.001);
            return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
        }

        static constexpr float hysteresisDb = 3.0f;

        double sampleRate = 48000.0;
        float attackCoefficient = 0.5f;
        float releaseCoefficient = 0.001f;
        float envelope = 0.0f;
        float gainDb = 0.0f;
        bool open = false;
    };
}
