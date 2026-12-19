#pragma once

// Inter-sample peak detector: a 4x polyphase interpolator built from a
// Blackman-windowed sinc, 16 taps per phase. Four interpolated values are
// evaluated for every input sample, so a peak that falls between two samples
// (the case a sample-peak meter reports as 0 dBFS) is measured directly.
//
// The coefficients are rate independent and are built once in prepare(), so
// processSample() is a handful of multiply-adds and never allocates.

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::truepeak
{
    class Detector
    {
    public:
        static constexpr int oversampling = 4;
        static constexpr int tapsPerPhase = 16;

        void prepare() noexcept
        {
            designCoefficients();
            reset();
        }

        void reset() noexcept
        {
            history.fill (0.0f);
            position = 0;
        }

        /** Returns the largest magnitude among the input sample and the four
            interpolated values that follow it. */
        float processSample (float input) noexcept
        {
            history[(size_t) position] = input;

            auto peak = std::abs (input);

            for (int phase = 0; phase < oversampling; ++phase)
            {
                const auto* phaseCoefficients = coefficients.data() + phase * tapsPerPhase;

                auto sum = 0.0f;
                auto index = position;

                for (int tap = 0; tap < tapsPerPhase; ++tap)
                {
                    sum += phaseCoefficients[tap] * history[(size_t) index];

                    if (--index < 0)
                        index += tapsPerPhase;
                }

                peak = std::max (peak, std::abs (sum));
            }

            if (++position >= tapsPerPhase)
                position = 0;

            return peak;
        }

    private:
        static constexpr double pi = 3.14159265358979323846;

        void designCoefficients() noexcept
        {
            constexpr int totalTaps = oversampling * tapsPerPhase;
            constexpr double centre = (totalTaps - 1) * 0.5;

            std::array<double, totalTaps> prototype {};

            for (int i = 0; i < totalTaps; ++i)
            {
                const auto offset = ((double) i - centre) / (double) oversampling;
                const auto sinc = std::abs (offset) < 1.0e-9
                                      ? 1.0
                                      : std::sin (pi * offset) / (pi * offset);
                const auto phase = 2.0 * pi * (double) i / (double) (totalTaps - 1);
                const auto window = 0.42 - 0.5 * std::cos (phase) + 0.08 * std::cos (2.0 * phase);

                prototype[(size_t) i] = sinc * window;
            }

            // Each polyphase branch must pass DC at exactly unity, otherwise the
            // meter reads a fraction of a dB low on low-frequency material.
            for (int phaseIndex = 0; phaseIndex < oversampling; ++phaseIndex)
            {
                auto sum = 0.0;

                for (int tap = 0; tap < tapsPerPhase; ++tap)
                    sum += prototype[(size_t) (phaseIndex + oversampling * tap)];

                const auto scale = sum != 0.0 ? 1.0 / sum : 0.0;

                for (int tap = 0; tap < tapsPerPhase; ++tap)
                    coefficients[(size_t) (phaseIndex * tapsPerPhase + tap)]
                        = (float) (prototype[(size_t) (phaseIndex + oversampling * tap)] * scale);
            }
        }

        std::array<float, oversampling * tapsPerPhase> coefficients {};
        std::array<float, tapsPerPhase> history {};
        int position = 0;
    };
}
