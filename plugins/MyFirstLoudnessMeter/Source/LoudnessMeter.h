#pragma once

// ITU-R BS.1770-4 loudness measurement: K-weighting (pre-filter shelf + RLB
// high-pass), momentary (400 ms) and short-term (3 s) windows, and an
// integrated value with absolute (-70 LUFS) and relative (-10 LU) gating.
//
// Deliberately free of JUCE so the maths can be checked against the standard
// with a plain compiler. prepare() is the only allocating call; process() only
// touches fixed-size state, so it is safe on the audio thread.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <vector>

namespace waives::dsp
{
    class LoudnessMeter
    {
    public:
        static constexpr float silenceLufs = -100.0f;
        static constexpr float absoluteGateLufs = -70.0f;
        static constexpr int segmentMilliseconds = 100;
        static constexpr int momentarySegments = 4;    // 400 ms
        static constexpr int shortTermSegments = 30;   // 3 s

        void prepare (double newSampleRate, int numChannels, double historySeconds = 3600.0)
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
            channels = std::clamp (numChannels, 1, maxChannels);
            segmentLength = std::max (1, (int) std::lround (sampleRate * segmentMilliseconds / 1000.0));

            designFilters();

            const auto blocks = (int) std::lround (historySeconds * 1000.0 / segmentMilliseconds);
            maxBlocks = std::max (momentarySegments, blocks);
            blockMeanSquare.assign ((size_t) maxBlocks, 0.0f);

            reset();
        }

        void reset() noexcept
        {
            for (auto& filter : shelfFilters)
                filter.reset();

            for (auto& filter : highPassFilters)
                filter.reset();

            for (auto& segment : segments)
                segment = {};

            segmentIndex = 0;
            segmentsFilled = 0;
            segmentSamples = 0;

            blockWrite = 0;
            blockCount = 0;

            peak.store (0.0f, std::memory_order_relaxed);
            momentary.store (silenceLufs, std::memory_order_relaxed);
            shortTerm.store (silenceLufs, std::memory_order_relaxed);
            integrated.store (silenceLufs, std::memory_order_relaxed);
        }

        /** Drops the measurement history but keeps the filters running, so the
            reset itself does not click. The windows restart from silence. */
        void resetIntegrated() noexcept
        {
            for (auto& segment : segments)
                segment = {};

            segmentIndex = 0;
            segmentsFilled = 0;
            segmentSamples = 0;

            blockWrite = 0;
            blockCount = 0;

            momentary.store (silenceLufs, std::memory_order_relaxed);
            shortTerm.store (silenceLufs, std::memory_order_relaxed);
            integrated.store (silenceLufs, std::memory_order_relaxed);
        }

        void process (const float* const* data, int numChannels, int numSamples) noexcept
        {
            if (data == nullptr || numSamples <= 0 || segmentLength <= 0)
                return;

            const auto usableChannels = std::min (numChannels, channels);
            auto blockPeak = 0.0f;

            for (int i = 0; i < numSamples; ++i)
            {
                auto sumOfSquares = 0.0;

                for (int channel = 0; channel < usableChannels; ++channel)
                {
                    const auto input = (double) data[channel][i];
                    const auto weighted = highPassFilters[(size_t) channel].process (
                        shelfFilters[(size_t) channel].process (input));

                    sumOfSquares += weighted * weighted;
                    blockPeak = std::max (blockPeak, (float) std::abs (input));
                }

                auto& segment = segments[(size_t) segmentIndex];
                segment.sum += sumOfSquares;
                ++segment.count;

                if (++segmentSamples >= segmentLength)
                    completeSegment();
            }

            auto previousPeak = peak.load (std::memory_order_relaxed);

            while (previousPeak < blockPeak
                   && ! peak.compare_exchange_weak (previousPeak, blockPeak,
                                                    std::memory_order_relaxed))
            {
            }
        }

        float getMomentaryLufs() const noexcept { return momentary.load (std::memory_order_relaxed); }
        float getShortTermLufs() const noexcept { return shortTerm.load (std::memory_order_relaxed); }
        float getIntegratedLufs() const noexcept { return integrated.load (std::memory_order_relaxed); }

        /** Sample peak since the last call, in dBFS. Reading it clears it. */
        float readPeakDb() noexcept
        {
            const auto value = peak.exchange (0.0f, std::memory_order_relaxed);

            return value > 0.0f ? (float) (20.0 * std::log10 ((double) value)) : silenceLufs;
        }

        double getSampleRate() const noexcept { return sampleRate; }

    private:
        static constexpr int maxChannels = 2;
        static constexpr double pi = 3.14159265358979323846;

        struct Segment
        {
            double sum = 0.0;
            int count = 0;
        };

        // Transposed direct form II in double precision: the K-weighting has a
        // low corner, and single precision state would drift over hours.
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;

            void set (double nb0, double nb1, double nb2, double na1, double na2) noexcept
            {
                b0 = nb0; b1 = nb1; b2 = nb2; a1 = na1; a2 = na2;
            }

            void reset() noexcept { z1 = 0.0; z2 = 0.0; }

            double process (double x) noexcept
            {
                const auto y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        void designFilters() noexcept
        {
            // These forms reproduce the standard's 48 kHz coefficient table and
            // stay correct at any other rate.
            constexpr double shelfGainDb = 3.999843853973347;
            constexpr double shelfQ = 0.7071752369554196;
            constexpr double shelfFrequency = 1681.974450955533;

            const auto k = std::tan (pi * shelfFrequency / sampleRate);
            const auto vh = std::pow (10.0, shelfGainDb / 20.0);
            const auto vb = std::pow (vh, 0.4996667741545416);
            const auto a0 = 1.0 + k / shelfQ + k * k;

            const auto sb0 = (vh + vb * k / shelfQ + k * k) / a0;
            const auto sb1 = 2.0 * (k * k - vh) / a0;
            const auto sb2 = (vh - vb * k / shelfQ + k * k) / a0;
            const auto sa1 = 2.0 * (k * k - 1.0) / a0;
            const auto sa2 = (1.0 - k / shelfQ + k * k) / a0;

            constexpr double highPassQ = 0.5003270373238773;
            constexpr double highPassFrequency = 38.13547087602444;

            const auto kh = std::tan (pi * highPassFrequency / sampleRate);
            const auto ha0 = 1.0 + kh / highPassQ + kh * kh;

            const auto ha1 = 2.0 * (kh * kh - 1.0) / ha0;
            const auto ha2 = (1.0 - kh / highPassQ + kh * kh) / ha0;

            for (auto& filter : shelfFilters)
                filter.set (sb0, sb1, sb2, sa1, sa2);

            for (auto& filter : highPassFilters)
                filter.set (1.0, -2.0, 1.0, ha1, ha2);
        }

        static float loudnessFromMeanSquare (double meanSquare) noexcept
        {
            if (! (meanSquare > 0.0))
                return silenceLufs;

            return (float) (-0.691 + 10.0 * std::log10 (meanSquare));
        }

        double meanSquareOver (int segmentCount) const noexcept
        {
            auto sum = 0.0;
            auto count = 0;

            for (int i = 0; i < segmentCount; ++i)
            {
                const auto& segment = segments[(size_t) ((segmentIndex - i + shortTermSegments)
                                                          % shortTermSegments)];
                sum += segment.sum;
                count += segment.count;
            }

            return count > 0 ? sum / (double) count : 0.0;
        }

        void completeSegment() noexcept
        {
            segmentSamples = 0;
            segmentsFilled = std::min (segmentsFilled + 1, shortTermSegments);
            segmentIndex = (segmentIndex + 1) % shortTermSegments;
            segments[(size_t) segmentIndex] = {};

            // A window is only meaningful once it is full; reporting the mean of
            // a partial window would show a loud reading for a single click.
            momentary.store (segmentsFilled >= momentarySegments
                                 ? loudnessFromMeanSquare (meanSquareOver (momentarySegments))
                                 : silenceLufs,
                             std::memory_order_relaxed);

            shortTerm.store (segmentsFilled >= shortTermSegments
                                 ? loudnessFromMeanSquare (meanSquareOver (shortTermSegments))
                                 : silenceLufs,
                             std::memory_order_relaxed);

            if (segmentsFilled >= momentarySegments)
                pushBlock ((float) meanSquareOver (momentarySegments));
        }

        void pushBlock (float meanSquare) noexcept
        {
            blockMeanSquare[(size_t) blockWrite] = meanSquare;
            blockWrite = (blockWrite + 1) % maxBlocks;
            blockCount = std::min (blockCount + 1, maxBlocks);

            integrated.store (computeIntegrated(), std::memory_order_relaxed);
        }

        float computeIntegrated() const noexcept
        {
            auto absoluteSum = 0.0;
            auto absoluteCount = 0;

            for (int i = 0; i < blockCount; ++i)
            {
                const auto meanSquare = (double) blockMeanSquare[(size_t) i];

                if (loudnessFromMeanSquare (meanSquare) > absoluteGateLufs)
                {
                    absoluteSum += meanSquare;
                    ++absoluteCount;
                }
            }

            if (absoluteCount == 0)
                return silenceLufs;

            const auto relativeGate = loudnessFromMeanSquare (absoluteSum / absoluteCount) - 10.0;

            auto gatedSum = 0.0;
            auto gatedCount = 0;

            for (int i = 0; i < blockCount; ++i)
            {
                const auto meanSquare = (double) blockMeanSquare[(size_t) i];
                const auto loudness = loudnessFromMeanSquare (meanSquare);

                if (loudness > absoluteGateLufs && loudness > relativeGate)
                {
                    gatedSum += meanSquare;
                    ++gatedCount;
                }
            }

            if (gatedCount == 0)
                return silenceLufs;

            return loudnessFromMeanSquare (gatedSum / gatedCount);
        }

        double sampleRate = 48000.0;
        int channels = 2;
        int segmentLength = 4800;
        int maxBlocks = 36000;

        Biquad shelfFilters[maxChannels];
        Biquad highPassFilters[maxChannels];

        Segment segments[shortTermSegments] {};
        int segmentIndex = 0;
        int segmentsFilled = 0;
        int segmentSamples = 0;

        std::vector<float> blockMeanSquare;
        int blockWrite = 0;
        int blockCount = 0;

        std::atomic<float> peak { 0.0f };
        std::atomic<float> momentary { silenceLufs };
        std::atomic<float> shortTerm { silenceLufs };
        std::atomic<float> integrated { silenceLufs };
    };
}
