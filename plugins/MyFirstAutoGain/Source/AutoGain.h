#pragma once

#include <algorithm>
#include <cmath>

namespace waives::dsp
{
    // Program level matcher: a linked RMS detector drives one slow gain so the
    // average level converges on a target instead of chasing each transient.
    // The gain moves at control rate (one tick per controlInterval samples) and
    // is interpolated per sample, so the audio thread only runs a log/exp a few
    // hundred times per second rather than once per sample.
    class AutoGain
    {
    public:
        struct Settings
        {
            float targetDb   = -18.0f;
            float maxGainDb  = 12.0f;   // symmetric limit on the applied gain
            float gateDb     = -70.0f;  // below this the gain holds still
            float attackMs   = 20.0f;
            float releaseMs  = 400.0f;
        };

        static constexpr int controlInterval = 32;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;

            // 100 ms averaging: long enough to smooth a bass cycle, short
            // enough to follow a phrase.
            detectorCoefficient = (float) std::exp (-1.0 / (0.1 * sampleRate));

            reset();
        }

        void reset() noexcept
        {
            meanSquare = 0.0f;
            gainDb = 0.0f;
            levelDb = silenceFloorDb;
            currentGain = 1.0f;
            gainStep = 0.0f;
            samplesUntilUpdate = controlInterval;
        }

        void setSettings (const Settings& newSettings) noexcept
        {
            settings = newSettings;

            // One step per control tick, so the coefficient already accounts
            // for the decimation and the time constants stay in real time.
            attackCoefficient  = timeCoefficient (settings.attackMs);
            releaseCoefficient = timeCoefficient (settings.releaseMs);
        }

        /** Call once per sample with the loudest |x| across all channels.
            Returns the linear gain for this sample. */
        float processDetector (float peak) noexcept
        {
            meanSquare = detectorCoefficient * meanSquare
                         + (1.0f - detectorCoefficient) * peak * peak;

            if (--samplesUntilUpdate <= 0)
            {
                samplesUntilUpdate = controlInterval;
                updateControl();
            }

            currentGain += gainStep;
            return currentGain;
        }

        float getGainDb() const noexcept { return gainDb; }
        float getLevelDb() const noexcept { return levelDb; }

    private:
        static constexpr float silenceFloorDb = -120.0f;

        float timeCoefficient (float milliseconds) const noexcept
        {
            const auto seconds = std::max (1.0e-4f, milliseconds * 0.001f);
            return (float) std::exp (-(double) controlInterval / ((double) seconds * sampleRate));
        }

        void updateControl() noexcept
        {
            levelDb = 10.0f * std::log10 (std::max (meanSquare, 1.0e-12f));

            // Below the gate the level is too uncertain to act on; holding the
            // gain avoids boosting room noise during pauses.
            if (levelDb > settings.gateDb)
            {
                const auto desiredDb = std::clamp (settings.targetDb - levelDb,
                                                   -settings.maxGainDb,
                                                   settings.maxGainDb);
                const auto coefficient = desiredDb < gainDb ? attackCoefficient
                                                            : releaseCoefficient;
                gainDb = coefficient * gainDb + (1.0f - coefficient) * desiredDb;
            }

            const auto targetGain = std::pow (10.0f, gainDb * 0.05f);
            gainStep = (targetGain - currentGain) / (float) controlInterval;
        }

        Settings settings;
        double sampleRate = 48000.0;
        float detectorCoefficient = 0.0f;
        float attackCoefficient = 0.0f;
        float releaseCoefficient = 0.0f;
        float meanSquare = 0.0f;
        float gainDb = 0.0f;
        float levelDb = silenceFloorDb;
        float currentGain = 1.0f;
        float gainStep = 0.0f;
        int samplesUntilUpdate = controlInterval;
    };
}
