#pragma once

// Helpers specific to the aligner: a smoothed L/R correlation meter for the
// editor readout and a mean-removed cross-correlation search used by the
// auto-align button. Both are plain arithmetic so neither allocates.

#include <algorithm>
#include <cmath>

namespace waives::stereoaligner
{
    // One-pole average of L*R, L*L and R*R. Reading it gives the Pearson
    // correlation of the last few hundred milliseconds, which is exactly what
    // "are these two mics in phase" means.
    class CorrelationMeter
    {
    public:
        void prepare (double sampleRate) noexcept
        {
            const auto tau = 0.08;
            coefficient = sampleRate > 0.0
                              ? (float) (1.0 - std::exp (-1.0 / (tau * sampleRate)))
                              : 0.01f;
            reset();
        }

        void reset() noexcept { xy = 0.0f; xx = 0.0f; yy = 0.0f; }

        void push (float left, float right) noexcept
        {
            xy += coefficient * (left * right - xy);
            xx += coefficient * (left * left - xx);
            yy += coefficient * (right * right - yy);
        }

        float get() const noexcept
        {
            const auto denominator = std::sqrt (xx * yy);

            if (! (denominator > 1.0e-12f))
                return 0.0f;

            return std::clamp (xy / denominator, -1.0f, 1.0f);
        }

    private:
        float coefficient = 0.01f;
        float xy = 0.0f;
        float xx = 0.0f;
        float yy = 0.0f;
    };

    struct AlignmentResult
    {
        int lagSamples = 0;   // positive: the right channel is late
        float correlation = 0.0f;
        bool valid = false;
    };

    /** Searches the lag in [-maxLag, maxLag] that maximises the normalised
        cross-correlation of two mean-removed windows. Each lag is normalised by
        its own overlap energy, so a short overlap cannot win just by being
        short. */
    inline AlignmentResult findBestLag (const float* left, const float* right,
                                        int numFrames, int maxLag) noexcept
    {
        AlignmentResult result;

        if (left == nullptr || right == nullptr || numFrames < 64 || maxLag < 1)
            return result;

        double meanLeft = 0.0;
        double meanRight = 0.0;

        for (int i = 0; i < numFrames; ++i)
        {
            meanLeft += (double) left[i];
            meanRight += (double) right[i];
        }

        meanLeft /= (double) numFrames;
        meanRight /= (double) numFrames;

        int bestLag = 0;
        double best = -1.0;

        for (int lag = -maxLag; lag <= maxLag; ++lag)
        {
            const auto start = std::max (0, -lag);
            const auto end = std::min (numFrames, numFrames - lag);

            double sum = 0.0;
            double energyLeft = 0.0;
            double energyRight = 0.0;

            for (int n = start; n < end; ++n)
            {
                const auto l = (double) left[n] - meanLeft;
                const auto r = (double) right[n + lag] - meanRight;

                sum += l * r;
                energyLeft += l * l;
                energyRight += r * r;
            }

            const auto denominator = std::sqrt (energyLeft * energyRight);

            if (! (denominator > 1.0e-12))
                continue;

            const auto correlation = sum / denominator;

            // Strictly greater keeps the smallest |lag| on a tie, which is the
            // less intrusive alignment when the source is periodic.
            if (correlation > best)
            {
                best = correlation;
                bestLag = lag;
            }
        }

        if (best < 0.2)
            return result;

        result.lagSamples = bestLag;
        result.correlation = (float) best;
        result.valid = true;
        return result;
    }
}
