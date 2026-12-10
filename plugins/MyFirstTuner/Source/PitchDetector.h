#pragma once

// Monophonic pitch detection for the tuner. The editor calls analyse() from
// the message thread; nothing here allocates. The detector uses the normalised
// square difference function (McLeod's MPM) and picks the first peak close to
// the global maximum, which keeps a strong second harmonic from producing an
// octave error.

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::tuner
{
    constexpr int maxAnalysisWindow = 8192;
    constexpr int maxTau = maxAnalysisWindow / 2;

    struct Reading
    {
        double frequency  = 0.0;
        double confidence = 0.0;
        int    midiNote   = -1;
        double cents      = 0.0;
        bool   valid      = false;
    };

    inline const char* noteName (int midiNote) noexcept
    {
        static const char* const names[] = { "C", "C#", "D", "D#", "E", "F",
                                             "F#", "G", "G#", "A", "A#", "B" };

        return names[((midiNote % 12) + 12) % 12];
    }

    inline Reading readingForFrequency (double frequency, double confidence,
                                        double referenceA4) noexcept
    {
        Reading reading;

        if (frequency <= 0.0 || referenceA4 <= 0.0)
            return reading;

        const auto exactNote = 69.0 + 12.0 * std::log2 (frequency / referenceA4);
        const auto nearest = (int) std::lround (exactNote);

        reading.frequency  = frequency;
        reading.confidence = std::clamp (confidence, 0.0, 1.0);
        reading.midiNote   = nearest;
        reading.cents      = 100.0 * (exactNote - (double) nearest);
        reading.valid      = true;

        return reading;
    }

    /** Detects the fundamental of a monophonic frame.

        Returns an invalid reading for silence, for noise whose NSDF never
        rises above the confidence threshold, and for frequencies outside the
        20 Hz - 2 kHz range the tuner covers.
    */
    inline Reading analyse (const float* frame, int numSamples, double sampleRate,
                            double referenceA4, double confidenceThreshold = 0.6) noexcept
    {
        Reading reading;

        if (frame == nullptr || numSamples < 128 || sampleRate <= 0.0)
            return reading;

        numSamples = std::min (numSamples, maxAnalysisWindow);

        double sum = 0.0;
        double sumSquares = 0.0;

        for (int i = 0; i < numSamples; ++i)
        {
            const auto value = (double) frame[i];
            sum += value;
            sumSquares += value * value;
        }

        const auto count = (double) numSamples;
        const auto energy = sumSquares - sum * sum / count;

        if (! std::isfinite (energy) || energy <= 1.0e-10)
            return reading;

        const auto rms = std::sqrt (energy / count);

        // Below about -100 dBFS every input is noise, not a note.
        if (rms < 1.0e-5)
            return reading;

        const auto tauMin = std::max (2, (int) std::floor (sampleRate / 2000.0));
        const auto tauMax = std::min (numSamples / 2, maxTau);

        if (tauMax <= tauMin + 2)
            return reading;

        // Analyse runs on the message thread; keep the ~32 KB table off the
        // stack, which can be small on some hosts.
        static thread_local std::array<double, (size_t) maxTau + 1> nsdf {};
        double headSum = 0.0, headSquares = 0.0;
        double tailSum = 0.0, tailSquares = 0.0;

        for (int i = 0; i < numSamples - tauMin; ++i)
        {
            const auto value = (double) frame[i];
            headSum += value;
            headSquares += value * value;
        }

        for (int i = tauMin; i < numSamples; ++i)
        {
            const auto value = (double) frame[i];
            tailSum += value;
            tailSquares += value * value;
        }

        int start = tauMin;
        bool crossedZero = false;

        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (tau > tauMin)
            {
                const auto headIndex = numSamples - tau;
                const auto headValue = (double) frame[headIndex];
                headSum -= headValue;
                headSquares -= headValue * headValue;

                const auto tailValue = (double) frame[tau - 1];
                tailSum -= tailValue;
                tailSquares -= tailValue * tailValue;
            }

            const auto length = (double) (numSamples - tau);
            const auto headVariance = headSquares - headSum * headSum / length;
            const auto tailVariance = tailSquares - tailSum * tailSum / length;
            const auto denominator = headVariance + tailVariance;

            double value = 0.0;

            if (denominator > 1.0e-12)
            {
                double cross = 0.0;

                for (int i = 0; i < numSamples - tau; ++i)
                    cross += (double) frame[i] * (double) frame[i + tau];

                // Remove the DC term from the covariance so a constant offset
                // cannot fake a slow oscillation.
                const auto covariance = cross - headSum * tailSum / length;
                value = 2.0 * covariance / denominator;
            }

            nsdf[(size_t) tau] = value;

            if (! crossedZero && tau > tauMin + 2 && value < 0.0)
            {
                crossedZero = true;
                start = tau;
            }
        }

        int bestTau = -1;
        double bestValue = -2.0;

        for (int tau = start; tau <= tauMax; ++tau)
        {
            if (nsdf[(size_t) tau] > bestValue)
            {
                bestValue = nsdf[(size_t) tau];
                bestTau = tau;
            }
        }

        if (bestTau < 0 || bestValue < confidenceThreshold)
            return reading;

        // MPM: the first peak within 10 % of the global maximum is the period,
        // not a multiple of it.
        int chosen = bestTau;

        for (int tau = start + 1; tau < tauMax; ++tau)
        {
            if (nsdf[(size_t) tau] >= 0.9 * bestValue
                && nsdf[(size_t) tau] > nsdf[(size_t) (tau - 1)]
                && nsdf[(size_t) tau] >= nsdf[(size_t) (tau + 1)])
            {
                chosen = tau;
                break;
            }
        }

        auto offset = 0.0;

        if (chosen > tauMin && chosen < tauMax)
        {
            const auto previous = nsdf[(size_t) (chosen - 1)];
            const auto current  = nsdf[(size_t) chosen];
            const auto next     = nsdf[(size_t) (chosen + 1)];
            const auto curvature = previous - 2.0 * current + next;

            if (std::abs (curvature) > 1.0e-12)
                offset = std::clamp (0.5 * (previous - next) / curvature, -0.5, 0.5);
        }

        const auto period = (double) chosen + offset;

        if (period <= 0.0)
            return reading;

        const auto frequency = sampleRate / period;

        if (frequency < 20.0 || frequency > 2000.0)
            return reading;

        return readingForFrequency (frequency, bestValue, referenceA4);
    }
}
