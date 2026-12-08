#pragma once

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace waives::spectral
{
    // Short-time Fourier transform compressor. A 1024-point FFT with 75 %
    // overlap gives ~21 Hz resolution at 48 kHz and a fixed latency of one
    // frame. Everything is allocated in prepare(); processSample() only does
    // arithmetic, so it is safe to call from the audio thread.
    class SpectralCompressor
    {
    public:
        static constexpr int fftOrder = 10;
        static constexpr int fftSize  = 1 << fftOrder;
        static constexpr int hopSize  = fftSize / 4;
        static constexpr int numBins  = fftSize / 2 + 1;
        static constexpr int latency  = fftSize;

        SpectralCompressor() : fft (fftOrder) {}

        void prepare (double newSampleRate, int numChannels)
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;

            window.resize ((size_t) fftSize);

            for (int i = 0; i < fftSize; ++i)
                window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (
                    2.0 * juce::MathConstants<double>::pi * (double) i / (double) fftSize);

            // Hann analysis + Hann synthesis at 75 % overlap sums to 1.5.
            // Compute it rather than hard-code so a change of window or hop
            // cannot silently alter the level.
            double windowPower = 0.0;

            for (int k = 0; k < fftSize / hopSize; ++k)
            {
                const auto index = (k * hopSize) % fftSize;
                windowPower += (double) window[(size_t) index] * (double) window[(size_t) index];
            }

            olaScale = windowPower > 0.0 ? (float) (1.0 / windowPower) : 1.0f;

            channels.assign ((size_t) juce::jmax (1, numChannels), ChannelState {});
            preparedChannels = juce::jmax (1, numChannels);

            for (auto& channel : channels)
            {
                channel.frame.assign ((size_t) fftSize, 0.0f);
                channel.fftData.assign ((size_t) fftSize * 2, 0.0f);
                channel.overlap.assign ((size_t) fftSize, 0.0f);
                channel.output.assign ((size_t) hopSize, 0.0f);
                channel.gain.assign ((size_t) numBins, 1.0f);
                channel.dryDelay.assign ((size_t) latency, 0.0f);
            }

            reset();
            updateCoefficients();
        }

        void reset()
        {
            for (auto& channel : channels)
            {
                std::fill (channel.frame.begin(), channel.frame.end(), 0.0f);
                std::fill (channel.fftData.begin(), channel.fftData.end(), 0.0f);
                std::fill (channel.overlap.begin(), channel.overlap.end(), 0.0f);
                std::fill (channel.output.begin(), channel.output.end(), 0.0f);
                std::fill (channel.gain.begin(), channel.gain.end(), 1.0f);
                std::fill (channel.dryDelay.begin(), channel.dryDelay.end(), 0.0f);
                channel.frameWrite = 0;
                channel.hopCount = 0;
                channel.outputRead = hopSize;
                channel.dryWrite = 0;
            }

            lastGainReductionDb.store (0.0f, std::memory_order_relaxed);
        }

        // Called once per block. Recomputing two exponentials is cheap, and it
        // keeps attack/release changes free of clicks.
        void setParameters (float thresholdDb, float ratio, float attackMs, float releaseMs)
        {
            threshold = juce::jlimit (-96.0f, 0.0f, thresholdDb);
            ratioValue = juce::jmax (1.0f, ratio);
            attackSeconds = juce::jmax (0.0001f, attackMs * 0.001f);
            releaseSeconds = juce::jmax (0.001f, releaseMs * 0.001f);
            updateCoefficients();
        }

        float processSample (int channelIndex, float input, float mix)
        {
            if (! isPrepared() || channelIndex < 0 || channelIndex >= preparedChannels)
                return input;

            auto& channel = channels[(size_t) channelIndex];

            const auto dry = channel.dryDelay[(size_t) channel.dryWrite];
            channel.dryDelay[(size_t) channel.dryWrite] = input;
            channel.dryWrite = (channel.dryWrite + 1) % latency;

            auto wet = 0.0f;

            if (channel.outputRead < hopSize)
                wet = channel.output[(size_t) channel.outputRead++];

            channel.frame[(size_t) channel.frameWrite] = input;
            channel.frameWrite = (channel.frameWrite + 1) % fftSize;

            if (++channel.hopCount >= hopSize)
            {
                processFrame (channel);
                channel.hopCount = 0;
            }

            const auto clampedMix = juce::jlimit (0.0f, 1.0f, mix);
            return wet * clampedMix + dry * (1.0f - clampedMix);
        }

        float getLastGainReductionDb() const noexcept
        {
            return lastGainReductionDb.load (std::memory_order_relaxed);
        }

        static constexpr int getLatencySamples() noexcept { return latency; }

    private:
        struct ChannelState
        {
            std::vector<float> frame;
            std::vector<float> fftData;
            std::vector<float> overlap;
            std::vector<float> output;
            std::vector<float> gain;
            std::vector<float> dryDelay;
            int frameWrite = 0;
            int hopCount = 0;
            int outputRead = hopSize;
            int dryWrite = 0;
        };

        bool isPrepared() const noexcept { return preparedChannels > 0 && ! channels.empty(); }

        void updateCoefficients()
        {
            const auto hopSeconds = (double) hopSize / sampleRate;
            attackCoefficient  = (float) std::exp (-hopSeconds / (double) attackSeconds);
            releaseCoefficient = (float) std::exp (-hopSeconds / (double) releaseSeconds);
        }

        void processFrame (ChannelState& channel)
        {
            for (int i = 0; i < fftSize; ++i)
            {
                const auto source = (channel.frameWrite + i) % fftSize;
                channel.fftData[(size_t) i] = channel.frame[(size_t) source]
                                              * window[(size_t) i];
            }

            for (int i = fftSize; i < fftSize * 2; ++i)
                channel.fftData[(size_t) i] = 0.0f;

            fft.performRealOnlyForwardTransform (channel.fftData.data(), true);

            // A Hann-windowed real sine of amplitude A leaves |X| = A * N / 4
            // in its bin, so this recovers an approximate per-bin amplitude.
            constexpr auto amplitudeScale = 4.0f / (float) fftSize;
            auto worstReductionDb = 0.0f;

            for (int bin = 0; bin < numBins; ++bin)
            {
                auto& real = channel.fftData[(size_t) (bin * 2)];
                auto& imag = channel.fftData[(size_t) (bin * 2 + 1)];

                const auto magnitude = std::sqrt (real * real + imag * imag);
                const auto levelDb = juce::Decibels::gainToDecibels (
                    magnitude * amplitudeScale, -120.0f);

                const auto over = levelDb - threshold;
                const auto targetReductionDb = over > 0.0f
                                                   ? over * (1.0f - 1.0f / ratioValue)
                                                   : 0.0f;
                const auto targetGain = juce::Decibels::decibelsToGain (-targetReductionDb);

                auto& smoothed = channel.gain[(size_t) bin];
                const auto coefficient = targetGain < smoothed ? attackCoefficient
                                                               : releaseCoefficient;
                smoothed = targetGain + coefficient * (smoothed - targetGain);

                real *= smoothed;
                imag *= smoothed;

                worstReductionDb = juce::jmax (worstReductionDb, -juce::Decibels::gainToDecibels (
                                                   smoothed, -120.0f));
            }

            lastGainReductionDb.store (worstReductionDb, std::memory_order_relaxed);

            fft.performRealOnlyInverseTransform (channel.fftData.data());

            for (int i = 0; i < fftSize; ++i)
                channel.overlap[(size_t) i] += channel.fftData[(size_t) i]
                                               * window[(size_t) i];

            for (int i = 0; i < hopSize; ++i)
                channel.output[(size_t) i] = channel.overlap[(size_t) i] * olaScale;

            std::memmove (channel.overlap.data(), channel.overlap.data() + hopSize,
                          (size_t) (fftSize - hopSize) * sizeof (float));
            std::memset (channel.overlap.data() + (fftSize - hopSize), 0,
                         (size_t) hopSize * sizeof (float));

            channel.outputRead = 0;
        }

        juce::dsp::FFT fft;
        std::vector<float> window;
        std::vector<ChannelState> channels;
        double sampleRate = 48000.0;
        int preparedChannels = 0;
        float olaScale = 1.0f / 1.5f;

        float threshold = -30.0f;
        float ratioValue = 4.0f;
        float attackSeconds = 0.01f;
        float releaseSeconds = 0.15f;
        float attackCoefficient = 0.0f;
        float releaseCoefficient = 0.0f;

        std::atomic<float> lastGainReductionDb { 0.0f };
    };
}
