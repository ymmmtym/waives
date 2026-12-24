#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace waives::dsp
{
    // Tempo estimation from an onset envelope: the positive difference of a
    // short-time RMS envelope is autocorrelated, and the shortest lag that
    // reaches 90 % of the peak wins, so a beat is not reported as half of it.
    //
    // Every buffer is a fixed array filled in prepare(); the audio thread only
    // writes into it, so a block never allocates.
    class TempoDetector
    {
    public:
        static constexpr int historySize = 1024;   // 10.2 s at a 10 ms hop
        static constexpr int maxWindow   = 400;    // 4 s of onset history
        static constexpr int analysisIntervalHops = 10;   // 10 Hz updates

        void prepare (double newSampleRate, int numChannels) noexcept
        {
            sampleRate   = std::max (8000.0, newSampleRate);
            hopSamples   = std::max (1, (int) std::lround (sampleRate * 0.01));
            hopSeconds   = (double) hopSamples / sampleRate;
            channelCount = std::max (1, numChannels);
            reset();
        }

        void reset() noexcept
        {
            history.fill (0.0f);
            previousEnvelope  = 0.0f;
            hopAccumulator    = 0.0;
            hopFilled         = 0;
            writeIndex        = 0;
            hopsSinceAnalysis = 0;
            bpm.store (0.0f, std::memory_order_relaxed);
            confidence.store (0.0f, std::memory_order_relaxed);
        }

        void setRange (float newMinBpm, float newMaxBpm) noexcept
        {
            const auto low  = std::clamp (newMinBpm, 20.0f, 300.0f);
            const auto high = std::clamp (newMaxBpm, 20.0f, 300.0f);
            minBpm = std::min (low, high - 1.0f);
            maxBpm = std::max (high, minBpm + 1.0f);
        }

        void setSensitivity (float newSensitivity) noexcept
        {
            sensitivity = std::clamp (newSensitivity, 0.0f, 1.0f);
        }

        void process (const float* const* channels, int numChannels, int numSamples) noexcept
        {
            const auto used = std::min (numChannels, channelCount);

            if (channels == nullptr || used <= 0)
                return;

            for (int i = 0; i < numSamples; ++i)
            {
                float sum = 0.0f;

                for (int channel = 0; channel < used; ++channel)
                    sum += channels[channel][i] * channels[channel][i];

                hopAccumulator += (double) sum;

                if (++hopFilled >= hopSamples)
                    finishHop();
            }
        }

        float getBpm() const noexcept { return bpm.load (std::memory_order_relaxed); }
        float getConfidence() const noexcept { return confidence.load (std::memory_order_relaxed); }

    private:
        void finishHop() noexcept
        {
            const auto hopEnergy = (double) hopSamples * (double) channelCount;
            const auto envelope  = (float) std::sqrt (hopAccumulator / hopEnergy);
            const auto onset     = std::max (0.0f, envelope - previousEnvelope);

            previousEnvelope = envelope;
            hopAccumulator   = 0.0;
            hopFilled        = 0;

            history[(size_t) writeIndex] = onset;
            writeIndex = (writeIndex + 1) % historySize;

            if (++hopsSinceAnalysis >= analysisIntervalHops)
            {
                hopsSinceAnalysis = 0;
                analyse();
            }
        }

        static float interpolate (const std::array<float, maxWindow>& source,
                                  float position, int length) noexcept
        {
            const auto index = (int) position;

            if (index + 1 >= length)
                return source[(size_t) std::min (index, length - 1)];

            const auto fraction = position - (float) index;

            return source[(size_t) index]
                     + fraction * (source[(size_t) index + 1] - source[(size_t) index]);
        }

        void analyse() noexcept
        {
            const auto windowLength = std::min (maxWindow, historySize);

            float peak = 0.0f;

            for (int i = 0; i < windowLength; ++i)
            {
                const auto index = (writeIndex - windowLength + i + 2 * historySize) % historySize;
                const auto value = history[(size_t) index];

                window[(size_t) i] = value;
                peak = std::max (peak, value);
            }

            if (peak <= 1.0e-7f)
            {
                confidence.store (0.0f, std::memory_order_relaxed);
                return;
            }

            // Sensitivity decides how small an onset may be and still count.
            const auto gate = peak * (1.0f - sensitivity) * 0.9f;

            for (int i = 0; i < windowLength; ++i)
                if (window[(size_t) i] < gate)
                    window[(size_t) i] = 0.0f;

            // Widen each onset over three hops. Without this a tempo whose
            // period sits between two hops (174 BPM at a 10 ms hop) correlates
            // best with twice its period, and the detector reports half tempo.
            for (int i = 0; i < windowLength; ++i)
            {
                const auto previousValue = window[(size_t) std::max (0, i - 1)];
                const auto nextValue     = window[(size_t) std::min (windowLength - 1, i + 1)];

                smoothed[(size_t) i] = (previousValue + window[(size_t) i] + nextValue) / 3.0f;
            }

            // Fractional lags (a quarter of a hop): a period that does not land
            // on a hop boundary still has to correlate with itself, otherwise a
            // tempo like 174 BPM is only found at twice its period.
            constexpr float lagStep = 0.25f;
            const auto firstLag = 60.0 / ((double) maxBpm * hopSeconds);
            const auto lastLag  = 60.0 / ((double) minBpm * hopSeconds);
            const auto lagCount = (int) std::floor ((lastLag - firstLag) / (double) lagStep) + 1;

            if (lagCount < 3)
            {
                confidence.store (0.0f, std::memory_order_relaxed);
                return;
            }

            float best = 0.0f;
            int bestIndex = 0;

            for (int index = 0; index < lagCount; ++index)
            {
                const auto lag = (float) firstLag + (float) index * lagStep;
                double numerator = 0.0, energyA = 0.0, energyB = 0.0;

                for (int i = 0; i + (int) lag + 1 < windowLength; ++i)
                {
                    const auto a = smoothed[(size_t) i];
                    const auto b = interpolate (smoothed, (float) i + lag, windowLength);

                    numerator += (double) a * (double) b;
                    energyA   += (double) a * (double) a;
                    energyB   += (double) b * (double) b;
                }

                const auto energy = std::sqrt (energyA * energyB);
                const auto r = energy > 1.0e-12 ? (float) (numerator / energy) : 0.0f;

                correlation[(size_t) index] = r;

                if (r > best)
                {
                    best = r;
                    bestIndex = index;
                }
            }

            if (bestIndex == 0 || best < 0.25f)
            {
                confidence.store (0.0f, std::memory_order_relaxed);
                return;
            }

            // The shortest lag that comes close to the peak is the beat itself,
            // not a multiple of it.
            int chosen = bestIndex;

            for (int index = 0; index <= bestIndex; ++index)
            {
                if (correlation[(size_t) index] >= 0.9f * best)
                {
                    chosen = index;
                    break;
                }
            }

            auto refined = (float) firstLag + (float) chosen * lagStep;

            if (chosen > 0 && chosen < lagCount - 1)
            {
                const auto y0 = correlation[(size_t) (chosen - 1)];
                const auto y1 = correlation[(size_t) chosen];
                const auto y2 = correlation[(size_t) (chosen + 1)];
                const auto curvature = y0 - 2.0f * y1 + y2;

                if (std::abs (curvature) > 1.0e-6f)
                    refined += 0.5f * (y0 - y2) / curvature * lagStep;
            }

            const auto detected = (float) (60.0 / ((double) refined * hopSeconds));
            const auto previous = bpm.load (std::memory_order_relaxed);

            // Follow a new tempo immediately, average small wobble.
            const auto steady = previous > 0.0f
                                  && std::abs (previous - detected) < 0.15f * detected;

            bpm.store (steady ? previous + 0.5f * (detected - previous) : detected,
                       std::memory_order_relaxed);
            confidence.store (std::min (1.0f, best), std::memory_order_relaxed);
        }

        std::array<float, historySize> history {};
        std::array<float, maxWindow>   window {};
        std::array<float, maxWindow>   smoothed {};
        std::array<float, 4 * maxWindow + 8> correlation {};

        double sampleRate = 48000.0;
        double hopSeconds = 0.01;
        int    hopSamples = 480;
        int    channelCount = 2;

        float minBpm = 60.0f;
        float maxBpm = 200.0f;
        float sensitivity = 0.5f;

        double hopAccumulator = 0.0;
        int    hopFilled = 0;
        int    writeIndex = 0;
        int    hopsSinceAnalysis = 0;
        float  previousEnvelope = 0.0f;

        std::atomic<float> bpm { 0.0f };
        std::atomic<float> confidence { 0.0f };
    };
}
