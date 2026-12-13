#pragma once

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace waives::spectral
{
    // Short-time Fourier transform noise suppressor. A 1024-point FFT with
    // 75 % overlap gives ~21 Hz resolution at 48 kHz and a fixed latency of one
    // frame. A learned per-bin noise amplitude is subtracted from the observed
    // magnitude (Wiener-style), then the gains are smoothed across frequency and
    // time so the residual does not "chirp".
    //
    // Everything is allocated in prepare(); processSample() only does
    // arithmetic, so it is safe to call from the audio thread.
    class SpectralDenoiser
    {
    public:
        static constexpr int fftOrder = 10;
        static constexpr int fftSize  = 1 << fftOrder;
        static constexpr int hopSize  = fftSize / 4;
        static constexpr int numBins  = fftSize / 2 + 1;
        static constexpr int latency  = fftSize;

        SpectralDenoiser() : fft (fftOrder) {}

        void prepare (double newSampleRate, int numChannels)
        {
            sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;

            window.resize ((size_t) fftSize);

            for (int i = 0; i < fftSize; ++i)
                window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (
                    2.0 * juce::MathConstants<double>::pi * (double) i / (double) fftSize);

            // Hann analysis + Hann synthesis at 75 % overlap sums to 1.5.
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
                channel.rawGain.assign ((size_t) numBins, 1.0f);
                channel.signalPower.assign ((size_t) numBins, 0.0f);
                channel.dryDelay.assign ((size_t) latency, 0.0f);
            }

            // The profile survives a sample-rate change so a rate switch does
            // not silently turn the suppression off.
            if ((int) noiseProfile.size() != numBins)
            {
                noiseProfile.assign ((size_t) numBins, 0.0f);
                profileReady.store (false, std::memory_order_relaxed);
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
                std::fill (channel.rawGain.begin(), channel.rawGain.end(), 1.0f);
                std::fill (channel.signalPower.begin(), channel.signalPower.end(), 0.0f);
                std::fill (channel.dryDelay.begin(), channel.dryDelay.end(), 0.0f);
                channel.frameWrite = 0;
                channel.hopCount = 0;
                channel.outputRead = hopSize;
                channel.dryWrite = 0;
            }

            lastAttenuationDb.store (0.0f, std::memory_order_relaxed);
        }

        // Only the profile goes away; the signal path keeps running so the
        // change is inaudible until the next frame.
        void clearNoiseProfile()
        {
            std::fill (noiseProfile.begin(), noiseProfile.end(), 0.0f);
            profileReady.store (false, std::memory_order_relaxed);
        }

        bool hasNoiseProfile() const noexcept
        {
            return profileReady.load (std::memory_order_relaxed);
        }

        void setLearning (bool shouldLearn) noexcept { learning = shouldLearn; }

        // Called once per block. Recomputing two exponentials is cheap and
        // keeps amount/release changes free of clicks.
        void setParameters (float amountPercent, float sensitivityDb, float smoothingPercent)
        {
            overSubtraction = juce::jlimit (0.0f, 2.0f, amountPercent * 0.02f);
            sensitivityGain = juce::Decibels::decibelsToGain (
                juce::jlimit (-18.0f, 18.0f, sensitivityDb));

            const auto smoothing = juce::jlimit (0.0f, 1.0f, smoothingPercent * 0.01f);
            releaseSeconds = 0.01f + 0.39f * smoothing * smoothing;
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

        float getLastAttenuationDb() const noexcept
        {
            return lastAttenuationDb.load (std::memory_order_relaxed);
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
            std::vector<float> rawGain;
            std::vector<float> signalPower;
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
            attackCoefficient  = (float) std::exp (-hopSeconds / 0.005);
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

            if (learning)
            {
                for (int bin = 0; bin < numBins; ++bin)
                {
                    const auto real = channel.fftData[(size_t) (bin * 2)];
                    const auto imag = channel.fftData[(size_t) (bin * 2 + 1)];
                    const auto amplitude = std::sqrt (real * real + imag * imag) * amplitudeScale;

                    auto& profile = noiseProfile[(size_t) bin];
                    profile += (amplitude - profile) * learnRate;
                }

                profileReady.store (true, std::memory_order_relaxed);
            }

            const auto suppress = ! learning && hasNoiseProfile();

            for (int bin = 0; bin < numBins; ++bin)
            {
                const auto real = channel.fftData[(size_t) (bin * 2)];
                const auto imag = channel.fftData[(size_t) (bin * 2 + 1)];

                auto gain = 1.0f;

                if (suppress)
                {
                    // The profile is stored in amplitude units (4 / N scaling),
                    // so the observed magnitude has to use the same scale.
                    const auto amplitude = std::sqrt (real * real + imag * imag)
                                           * amplitudeScale;
                    const auto noise = noiseProfile[(size_t) bin] * sensitivityGain;

                    // Decision-directed estimate: blend the previous observed
                    // power with the current one so a single quiet frame does
                    // not open a hole in the residual.
                    auto& tracked = channel.signalPower[(size_t) bin];
                    const auto estimate = 0.6f * tracked + 0.4f * amplitude * amplitude;
                    tracked = amplitude * amplitude;

                    const auto ratio = (noise * noise) / juce::jmax (estimate, 1.0e-20f);
                    gain = std::sqrt (juce::jmax (0.0f, 1.0f - overSubtraction * ratio));
                }

                channel.rawGain[(size_t) bin] = gain;
            }

            auto attenuationSum = 0.0f;

            for (int bin = 0; bin < numBins; ++bin)
            {
                const auto left  = channel.rawGain[(size_t) juce::jmax (0, bin - 1)];
                const auto right = channel.rawGain[(size_t) juce::jmin (numBins - 1, bin + 1)];
                const auto target = juce::jmax (floorGain,
                                                (left + 2.0f * channel.rawGain[(size_t) bin] + right) * 0.25f);

                auto& smoothed = channel.gain[(size_t) bin];
                const auto coefficient = target < smoothed ? attackCoefficient
                                                           : releaseCoefficient;
                smoothed = target + coefficient * (smoothed - target);

                channel.fftData[(size_t) (bin * 2)]     *= smoothed;
                channel.fftData[(size_t) (bin * 2 + 1)] *= smoothed;
                attenuationSum += -juce::Decibels::gainToDecibels (smoothed, -60.0f);
            }

            lastAttenuationDb.store (attenuationSum / (float) numBins,
                                     std::memory_order_relaxed);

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
        std::vector<float> noiseProfile;
        double sampleRate = 48000.0;
        int preparedChannels = 0;
        float olaScale = 1.0f / 1.5f;

        bool learning = false;
        float overSubtraction = 1.6f;
        float sensitivityGain = 1.0f;
        float releaseSeconds = 0.15f;
        float attackCoefficient = 0.0f;
        float releaseCoefficient = 0.0f;

        static constexpr float learnRate = 0.05f;
        static constexpr float floorGain = 0.03f;

        std::atomic<bool> profileReady { false };
        std::atomic<float> lastAttenuationDb { 0.0f };
    };
}
