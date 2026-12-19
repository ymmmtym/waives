#pragma once

// The de-plosive detector and low-shelf ducking. A 4th-order low pass measures
// the band plosives live in; the processing stage is a low shelf, so gain 0 dB
// is an exact passthrough and the rest of the spectrum keeps its phase.

#include "WaivesDsp.h"

#include <algorithm>
#include <cmath>

namespace waives::deplosive
{
    class DePlosive
    {
    public:
        void prepare (double newSampleRate)
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
            attackCoefficient = std::exp (-1.0 / (0.001 * sampleRate));
            reset();
            updateDetectorCoefficients();
            updateShelf();
        }

        void reset() noexcept
        {
            detectorLeft1.reset();
            detectorLeft2.reset();
            detectorRight1.reset();
            detectorRight2.reset();
            shelfLeft.reset();
            shelfRight.reset();
            envelope = 0.0f;
            gain = 1.0f;
            retuneCounter = 0;
            shelfIsIdentity = true;
            shelfLeft.setCoefficients (waives::dsp::identity());
            shelfRight.setCoefficients (waives::dsp::identity());
        }

        void setParameters (float frequencyHz, float thresholdDb,
                            float amount01, float releaseMs) noexcept
        {
            frequency = frequencyHz;
            threshold = std::pow (10.0f, thresholdDb / 20.0f);
            amount = std::clamp (amount01, 0.0f, 1.0f);
            releaseCoefficient = std::exp (-1.0f / (std::max (1.0f, releaseMs) * 0.001f
                                                     * (float) sampleRate));
            updateDetectorCoefficients();
        }

        void process (float& left, float& right) noexcept
        {
            const auto lowLeft = detectorLeft2.processSample (detectorLeft1.processSample (left));
            const auto lowRight = detectorRight2.processSample (detectorRight1.processSample (right));

            const auto peak = std::max (std::abs (lowLeft), std::abs (lowRight));
            const auto detectionCoefficient = peak > envelope ? attackCoefficient
                                                              : releaseCoefficient;
            envelope = detectionCoefficient * envelope
                       + (1.0f - detectionCoefficient) * peak;

            auto target = 1.0f;

            if (amount > 0.0f && threshold > 0.0f && envelope > threshold)
            {
                const auto overDb = 20.0f * std::log10 (envelope / threshold);
                const auto reductionDb = maxReductionDb * amount
                                         * std::min (1.0f, overDb / 12.0f);
                target = std::pow (10.0f, -reductionDb / 20.0f);
            }

            // Duck quickly, recover at the release time.
            const auto gainCoefficient = target < gain ? attackCoefficient
                                                       : releaseCoefficient;
            gain = gainCoefficient * gain + (1.0f - gainCoefficient) * target;

            if (++retuneCounter >= retuneInterval)
            {
                retuneCounter = 0;
                updateShelf();
            }

            left  = shelfLeft.processSample (left);
            right = shelfRight.processSample (right);
        }

    private:
        void updateDetectorCoefficients() noexcept
        {
            // Butterworth Qs for a 4th-order low pass.
            const auto first  = waives::dsp::lowPass (sampleRate, (double) frequency, 0.5411961);
            const auto second = waives::dsp::lowPass (sampleRate, (double) frequency, 1.3065630);

            detectorLeft1.setCoefficients (first);
            detectorLeft2.setCoefficients (second);
            detectorRight1.setCoefficients (first);
            detectorRight2.setCoefficients (second);
        }

        void updateShelf() noexcept
        {
            const auto gainDb = 20.0f * std::log10 (std::max (gain, 1.0e-6f));

            if (gainDb > -0.01f)
            {
                if (! shelfIsIdentity)
                {
                    shelfLeft.reset();
                    shelfRight.reset();
                    shelfIsIdentity = true;
                }

                shelfLeft.setCoefficients (waives::dsp::identity());
                shelfRight.setCoefficients (waives::dsp::identity());
            }
            else
            {
                shelfIsIdentity = false;

                const auto coefficients = waives::dsp::lowShelf (sampleRate,
                                                                 (double) frequency,
                                                                 (double) gainDb, 0.9);
                shelfLeft.setCoefficients (coefficients);
                shelfRight.setCoefficients (coefficients);
            }
        }

        static constexpr float maxReductionDb = 24.0f;
        static constexpr int retuneInterval = 32;

        double sampleRate = 48000.0;
        float frequency = 120.0f;
        float threshold = 0.0316228f;
        float amount = 1.0f;
        float attackCoefficient = 0.9f;
        float releaseCoefficient = 0.999f;
        float envelope = 0.0f;
        float gain = 1.0f;
        int retuneCounter = 0;
        bool shelfIsIdentity = true;

        waives::dsp::Biquad detectorLeft1, detectorLeft2, detectorRight1, detectorRight2;
        waives::dsp::Biquad shelfLeft, shelfRight;
    };
}
