#pragma once

// Monophonic pitch correction. The tracker is McLeod's normalised square
// difference function (MPM) running on a decimated mono sum, and the shifter is
// a two-tap delay line whose read position ramps by (1 - ratio) per sample, so
// the read rate equals the correction ratio.

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace waives::autotune
{
    struct Detection
    {
        double frequency  = 0.0;
        double confidence = 0.0;
        bool   valid      = false;
    };

    // A 42 ms window is long enough for a 60 Hz fundamental and short enough
    // that the correction does not lag behind a vibrato.
    class PitchTracker
    {
    public:
        static constexpr int windowSize = 256;
        static constexpr int maxTau     = 128;

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;

            // 4-8 kHz keeps the lag search cheap without losing the 60 Hz
            // period, which is 90-130 samples at the decimated rate.
            decimation = newSampleRate >= 32000.0 ? 8 : 4;
            decimatedRate = newSampleRate / (double) decimation;
            hopSize = std::max (16, (int) std::lround (decimatedRate * 0.01));

            // Two one-pole sections at 1.2 kHz before the samples are dropped,
            // so content above the decimated Nyquist cannot fold onto the notes.
            const auto omega = 2.0 * 3.14159265358979323846 * 1200.0 / newSampleRate;
            lowPassCoefficient = (float) (1.0 - std::exp (-omega));

            reset();
        }

        void reset() noexcept
        {
            window.fill (0.0f);
            nsdf.fill (0.0);
            writeIndex = 0;
            decimationCounter = 0;
            hopCounter = 0;
            lowPass1 = 0.0f;
            lowPass2 = 0.0f;
            last = {};
        }

        void process (const float* mono, int numSamples) noexcept
        {
            if (mono == nullptr)
                return;

            for (int i = 0; i < numSamples; ++i)
            {
                lowPass1 += lowPassCoefficient * (mono[i] - lowPass1);
                lowPass2 += lowPassCoefficient * (lowPass1 - lowPass2);

                if (++decimationCounter < decimation)
                    continue;

                decimationCounter = 0;
                window[(size_t) writeIndex] = lowPass2;
                writeIndex = (writeIndex + 1) % windowSize;

                if (++hopCounter >= hopSize)
                {
                    hopCounter = 0;
                    analyse();
                }
            }
        }

        Detection getDetection() const noexcept { return last; }

    private:
        void analyse() noexcept
        {
            last = {};

            // Oldest sample first, so the lag search runs in time order.
            std::array<double, (size_t) windowSize> frame {};
            double sum = 0.0;
            double sumSquares = 0.0;

            for (int i = 0; i < windowSize; ++i)
            {
                const auto value = (double) window[(size_t) ((writeIndex + i) % windowSize)];
                frame[(size_t) i] = value;
                sum += value;
                sumSquares += value * value;
            }

            const auto count = (double) windowSize;
            const auto energy = sumSquares - sum * sum / count;

            if (! (energy > 0.0))
                return;

            if (std::sqrt (energy / count) < 1.0e-5)
                return;

            const auto tauMin = std::max (2, (int) std::floor (decimatedRate / 1000.0));
            const auto tauMax = std::min (maxTau, (int) std::floor (decimatedRate / 60.0));

            if (tauMax <= tauMin + 2)
                return;

            int bestTau = -1;
            double bestValue = -2.0;

            for (int tau = tauMin; tau <= tauMax; ++tau)
            {
                const auto length = (double) (windowSize - tau);
                double cross = 0.0, headSum = 0.0, tailSum = 0.0;
                double headSquares = 0.0, tailSquares = 0.0;

                for (int i = 0; i < windowSize - tau; ++i)
                {
                    const auto head = frame[(size_t) i];
                    const auto tail = frame[(size_t) (i + tau)];
                    cross += head * tail;
                    headSum += head;
                    tailSum += tail;
                    headSquares += head * head;
                    tailSquares += tail * tail;
                }

                const auto denominator = (headSquares - headSum * headSum / length)
                                           + (tailSquares - tailSum * tailSum / length);

                const auto value = denominator > 1.0e-12
                                       ? 2.0 * (cross - headSum * tailSum / length) / denominator
                                       : 0.0;

                nsdf[(size_t) tau] = value;

                if (value > bestValue)
                {
                    bestValue = value;
                    bestTau = tau;
                }
            }

            if (bestTau < 0 || bestValue < 0.6)
                return;

            // The first peak close to the global maximum is the period, not a
            // multiple of it: that keeps a strong second harmonic from reading
            // as an octave.
            int chosen = bestTau;

            for (int tau = tauMin + 1; tau < tauMax; ++tau)
            {
                if (nsdf[(size_t) tau] >= 0.9 * bestValue
                    && nsdf[(size_t) tau] > nsdf[(size_t) (tau - 1)]
                    && nsdf[(size_t) tau] >= nsdf[(size_t) (tau + 1)])
                {
                    chosen = tau;
                    break;
                }
            }

            auto refined = (double) chosen;

            if (chosen > tauMin && chosen < tauMax)
            {
                const auto previous = nsdf[(size_t) (chosen - 1)];
                const auto current  = nsdf[(size_t) chosen];
                const auto next     = nsdf[(size_t) (chosen + 1)];
                const auto curvature = previous - 2.0 * current + next;

                if (std::abs (curvature) > 1.0e-12)
                    refined = (double) chosen + 0.5 * (previous - next) / curvature;
            }

            if (! (refined > 0.0))
                return;

            last.frequency  = decimatedRate / refined;
            last.confidence = bestValue;
            last.valid      = true;
        }

        double sampleRate     = 48000.0;
        double decimatedRate  = 6000.0;
        int    decimation     = 8;
        int    hopSize        = 60;
        float  lowPassCoefficient = 0.1f;
        float  lowPass1       = 0.0f;
        float  lowPass2       = 0.0f;
        int    decimationCounter = 0;
        int    hopCounter     = 0;
        int    writeIndex     = 0;

        std::array<float, (size_t) windowSize> window {};
        std::array<double, (size_t) maxTau + 2> nsdf {};
        Detection last {};
    };

    /** Snaps a fractional MIDI note to the nearest allowed note. Scale 0 is
        chromatic, 1 major, 2 natural minor. */
    inline double quantiseNote (double exactMidi, int key, int scale) noexcept
    {
        const auto nearest = (double) std::lround (exactMidi);

        if (scale <= 0)
            return nearest;

        static constexpr int majorDegrees[] = { 0, 2, 4, 5, 7, 9, 11 };
        static constexpr int minorDegrees[] = { 0, 2, 3, 5, 7, 8, 10 };

        const auto* degrees = scale == 1 ? majorDegrees : minorDegrees;

        auto best = nearest;
        auto bestDistance = 1.0e9;

        for (int candidate = (int) nearest - 6; candidate <= (int) nearest + 6; ++candidate)
        {
            const auto pitchClass = ((candidate - key) % 12 + 12) % 12;
            bool inScale = false;

            for (int degree = 0; degree < 7; ++degree)
                if (degrees[degree] == pitchClass)
                    inScale = true;

            if (! inScale)
                continue;

            const auto distance = std::abs ((double) candidate - exactMidi);

            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = (double) candidate;
            }
        }

        return best;
    }

    // Two taps half a window apart, crossfaded with complementary raised
    // cosines, so the read position ramps continuously and the gain never
    // steps. Both taps read the same delay line, and the dry signal is read
    // from the same line at half a window, which is the latency the shifter
    // reports.
    class Shifter
    {
    public:
        void prepare (int numChannels, double newSampleRate, double windowMilliseconds = 40.0)
        {
            channels = std::max (1, numChannels);
            windowSamples = std::max (64, (int) std::lround (newSampleRate * windowMilliseconds * 0.001));
            dryDelay = windowSamples / 2;
            capacity = windowSamples + 4;

            buffers.assign ((size_t) channels * (size_t) capacity, 0.0f);

            for (int i = 0; i < weightTableSize; ++i)
            {
                const auto tablePhase = (double) i / (double) (weightTableSize - 1);
                weightTable[(size_t) i] = (float) (0.5 * (1.0
                    - std::cos (2.0 * 3.14159265358979323846 * tablePhase)));
            }

            reset();
        }

        void reset() noexcept
        {
            std::fill (buffers.begin(), buffers.end(), 0.0f);
            writeIndex = 0;
            phase = 0.0;
            ratio = 1.0;
            targetRatio = 1.0;
        }

        void setTargetRatio (double newRatio) noexcept
        {
            targetRatio = std::clamp (newRatio, 0.25, 4.0);
        }

        /** One-pole coefficient for the ratio, derived from the retune time. */
        void setRatioSmoothing (float coefficient) noexcept
        {
            ratioCoefficient = std::clamp (coefficient, 0.0f, 1.0f);
        }

        int getLatencySamples() const noexcept { return dryDelay; }

        /** Blends the shifted signal with the latency-matched dry signal. The
            engagement ramp is read one value per sample. */
        void process (float* const* channelData, int numChannels, int numSamples,
                      juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>& engagement) noexcept
        {
            for (int n = 0; n < numSamples; ++n)
            {
                const auto blend = engagement.getNextValue();

                ratio += (targetRatio - ratio) * (double) ratioCoefficient;

                phase += (1.0 - ratio) / (double) windowSamples;

                if (phase >= 1.0)
                    phase -= 1.0;
                else if (phase < 0.0)
                    phase += 1.0;

                const auto firstDelay = phase * (double) windowSamples;
                auto secondPhase = phase + 0.5;

                if (secondPhase >= 1.0)
                    secondPhase -= 1.0;

                const auto secondDelay = secondPhase * (double) windowSamples;
                const auto firstWeight = weightAt (phase);
                const auto secondWeight = 1.0f - firstWeight;

                for (int channel = 0; channel < numChannels; ++channel)
                {
                    auto* line = buffers.data() + (size_t) channel * (size_t) capacity;
                    line[writeIndex] = channelData[channel][n];

                    const auto wet = firstWeight * readTap (line, firstDelay)
                                     + secondWeight * readTap (line, secondDelay);
                    const auto dry = readTap (line, (double) dryDelay);

                    channelData[channel][n] = dry + blend * (wet - dry);
                }

                writeIndex = (writeIndex + 1) % capacity;
            }
        }

    private:
        float weightAt (double position) const noexcept
        {
            const auto index = (int) std::lround (std::clamp (position, 0.0, 1.0)
                                                  * (double) (weightTableSize - 1));

            return weightTable[(size_t) std::clamp (index, 0, weightTableSize - 1)];
        }

        float readTap (const float* line, double delaySamples) const noexcept
        {
            auto readPosition = (double) writeIndex - delaySamples;

            while (readPosition < 0.0)
                readPosition += (double) capacity;

            const auto lower = (int) readPosition;
            const auto fraction = (float) (readPosition - (double) lower);
            const auto upper = (lower + 1) % capacity;

            return line[lower] + fraction * (line[upper] - line[lower]);
        }

        static constexpr int weightTableSize = 1024;

        int    channels      = 1;
        int    windowSamples = 1920;
        int    dryDelay      = 960;
        int    capacity      = 1924;
        int    writeIndex    = 0;
        double phase         = 0.0;
        double ratio         = 1.0;
        double targetRatio   = 1.0;
        float  ratioCoefficient = 0.01f;

        std::vector<float> buffers;
        std::array<float, (size_t) weightTableSize> weightTable {};
    };
}
