#pragma once

// Feed-forward downward expander. Below the threshold the output falls by
// (ratio - 1) dB for every dB the input falls, which is what separates an
// expander from a gate: a gate only opens or closes, an expander keeps a
// continuous, ratio-controlled slope. The range clamp caps the attenuation so
// the quietest passages lose definition but never disappear.

#include "WaivesDsp.h"

#include <algorithm>
#include <cmath>

namespace waives::expander
{
    struct Settings
    {
        float thresholdDb = -40.0f;
        float ratio       = 2.0f;
        float rangeDb     = 40.0f;
        float attackMs    = 5.0f;
        float releaseMs   = 120.0f;
        float kneeDb      = 6.0f;
    };

    /** Attenuation in dB for a detected level in dBFS. Never positive, and
        continuous through the knee: at the knee edge the quadratic section
        matches both the value and the slope of the linear section. */
    inline float gainReductionDb (float levelDb, const Settings& settings) noexcept
    {
        if (settings.ratio <= 1.0001f || settings.rangeDb <= 0.0f)
            return 0.0f;

        const auto below    = settings.thresholdDb - levelDb;
        const auto halfKnee = 0.5f * std::max (0.0f, settings.kneeDb);
        const auto slope    = settings.ratio - 1.0f;

        float reduction = 0.0f;

        if (halfKnee <= 0.0f)
            reduction = below > 0.0f ? slope * below : 0.0f;
        else if (below >= halfKnee)
            reduction = slope * below;
        else if (below > -halfKnee)
        {
            const auto offset = below + halfKnee;
            reduction = slope * offset * offset / (4.0f * halfKnee);
        }

        return -std::min (reduction, settings.rangeDb);
    }

    class Expander
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
            updateCoefficients();
            reset();
        }

        void reset() noexcept
        {
            envelope = 0.0f;
            gainDb   = 0.0f;
            holdCounter = holdSamples;
            detectorState = { 0.0f, 0.0f };
        }

        void setSettings (const Settings& newSettings) noexcept
        {
            settings = newSettings;
            updateCoefficients();
        }

        /** Stereo-linked peak detector: instant attack so a transient is seen
            on its first sample, one-pole release so the gain does not chatter
            between the cycles of a low note. The detector high pass keeps
            rumble from opening the expander. */
        float detect (float left, float right) noexcept
        {
            const auto peak = std::max (std::abs (highPass (left, 0)),
                                        std::abs (highPass (right, 1)));

            if (peak > envelope)
                envelope = peak;
            else
                envelope = envelope * releaseCoefficient + peak * (1.0f - releaseCoefficient);

            return envelope;
        }

        float processGain (float detectedPeak) noexcept
        {
            const auto levelDb  = detectedPeak > 1.0e-9f ? 20.0f * std::log10 (detectedPeak) : -120.0f;
            const auto targetDb = gainReductionDb (levelDb, settings);

            if (targetDb >= gainDb)
            {
                // At or above the threshold: hold the expander open and
                // release any attenuation. The hold also bridges the zero
                // crossings of a loud tone, whose instantaneous envelope dips
                // below the threshold twice per cycle.
                holdCounter = holdSamples;
                gainDb = targetDb + releaseCoefficient * (gainDb - targetDb);
            }
            else if (holdCounter > 0.0f)
            {
                holdCounter -= 1.0f;
            }
            else
            {
                gainDb = targetDb + attackCoefficient * (gainDb - targetDb);
            }

            if (std::abs (gainDb) < 1.0e-7f)
                return 1.0f;

            return std::pow (10.0f, gainDb / 20.0f);
        }

        float getGainReductionDb() const noexcept { return -gainDb; }

    private:
        // The high pass is on the audio, not on the rectified envelope: the
        // expander must not open on rumble below 20 Hz.
        float highPass (float sample, size_t channel) noexcept
        {
            auto& state = detectorState[channel];
            state += highPassCoefficient * (sample - state);
            return sample - state;
        }

        void updateCoefficients() noexcept
        {
            const auto attackSamples  = std::max (1.0, (double) settings.attackMs * 0.001 * sampleRate);
            const auto releaseSamples = std::max (1.0, (double) settings.releaseMs * 0.001 * sampleRate);

            attackCoefficient  = (float) std::exp (-1.0 / attackSamples);
            releaseCoefficient = (float) std::exp (-1.0 / releaseSamples);

            // A short hold keeps the gain from attacking before the detector
            // has seen the first peak of the signal.
            holdSamples = (float) std::max (1.0, 0.005 * sampleRate);

            const auto corner = 20.0;
            highPassCoefficient = (float) (1.0 - std::exp (-2.0 * 3.14159265358979323846 * corner / sampleRate));
        }

        Settings settings;
        double sampleRate = 48000.0;

        float envelope = 0.0f;
        float gainDb   = 0.0f;
        float holdCounter = 0.0f;
        float holdSamples = 0.0f;
        std::array<float, 2> detectorState { 0.0f, 0.0f };

        float attackCoefficient  = 0.0f;
        float releaseCoefficient = 0.0f;
        float highPassCoefficient = 0.0f;
    };
}
