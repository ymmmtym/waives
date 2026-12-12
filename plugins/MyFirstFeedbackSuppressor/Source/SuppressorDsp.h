#pragma once

// Automatic notch bank for live feedback control. A short FFT watches the
// spectrum, a narrow peak that stands out of the local floor for several
// consecutive frames is a howl, and each one gets a notch that fades in, is
// refreshed while it persists, and fades out after the hold time. Every buffer
// is sized in prepare(); the audio path allocates nothing.

#include "WaivesDsp.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace waives::feedback
{
    class Suppressor
    {
    public:
        static constexpr int maxNotches = 12;
        static constexpr int fftOrder   = 11;
        static constexpr int fftSize    = 1 << fftOrder;
        static constexpr int hopSize    = fftSize / 2;
        static constexpr int numBins    = fftSize / 2;

        // One filter state per channel: a shared state would run the notch at
        // twice the sample rate in stereo and move it an octave up.
        static constexpr int maxChannels = 2;

        // A single frame of a noise spectrum can look like a howl; three frames
        // at the same frequency cannot.
        static constexpr int confirmFrames = 3;

        static constexpr double notchRampSeconds = 0.05;
        static constexpr float absoluteFloorDb = -55.0f;

        void prepare (double newSampleRate)
        {
            sampleRate = newSampleRate;
            fft = std::make_unique<juce::dsp::FFT> (fftOrder);

            window.resize ((size_t) fftSize);

            for (int i = 0; i < fftSize; ++i)
                window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi
                                                            * (float) i / (float) (fftSize - 1));

            fftData.assign ((size_t) fftSize * 2, 0.0f);
            analysis.assign ((size_t) fftSize, 0.0f);
            magnitudeDb.assign ((size_t) numBins, -120.0f);

            rampStep = (float) (1.0 / (notchRampSeconds * std::max (1.0, sampleRate)));

            reset();
        }

        void reset() noexcept
        {
            std::fill (analysis.begin(), analysis.end(), 0.0f);
            std::fill (fftData.begin(), fftData.end(), 0.0f);

            analysisWrite = 0;
            candidateFrames = 0;
            candidateFrequency = 0.0f;

            for (auto& notch : notches)
                notch = Notch {};

            activeCount.store (0, std::memory_order_relaxed);
            detectedFrequency.store (0.0f, std::memory_order_relaxed);
        }

        void setMaxNotches (int count) noexcept
        {
            notchLimit = std::clamp (count, 1, maxNotches);

            for (int index = notchLimit; index < maxNotches; ++index)
                notches[(size_t) index].target = 0.0f;
        }

        void setQ (float q) noexcept
        {
            const auto clamped = std::clamp (q, 1.0f, 60.0f);

            if (std::abs (clamped - notchQ) < 1.0e-4f)
                return;

            notchQ = clamped;

            for (auto& notch : notches)
                if (notch.occupied)
                    for (auto& biquad : notch.biquads)
                        biquad.setCoefficients (waives::dsp::notch (sampleRate,
                                                                    (double) notch.frequency,
                                                                    (double) notchQ));
        }

        void setDepth (float mix) noexcept
        {
            depthMix = std::clamp (mix, 0.0f, 1.0f);

            for (auto& notch : notches)
                if (notch.occupied && notch.target > 0.0f)
                    notch.target = depthMix;
        }

        void setHoldSeconds (float seconds) noexcept { holdSeconds = std::max (0.05f, seconds); }
        void setSensitivityDb (float db) noexcept { sensitivityDb = std::max (0.0f, db); }

        void processBlock (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
        {
            if (fft == nullptr || numSamples <= 0)
                return;

            const auto channels = buffer.getNumChannels();

            if (channels <= 0)
                return;

            const auto holdFrames = std::max (1, (int) std::lround ((double) holdSeconds
                                                                   * sampleRate / (double) hopSize));

            for (int sample = 0; sample < numSamples; ++sample)
            {
                const auto analysisInput = channels > 1
                    ? 0.5f * (buffer.getSample (0, sample) + buffer.getSample (1, sample))
                    : buffer.getSample (0, sample);

                for (int channel = 0; channel < channels; ++channel)
                {
                    auto value = buffer.getSample (channel, sample);

                    for (auto& notch : notches)
                    {
                        if (notch.mix <= 1.0e-5f)
                            continue;

                        const auto slot = std::min (channel, maxChannels - 1);
                        const auto notched = notch.biquads[(size_t) slot].processSample (value);
                        value += notch.mix * (notched - value);
                    }

                    buffer.setSample (channel, sample, value);
                }

                for (auto& notch : notches)
                    advanceRamp (notch);

                analysis[(size_t) analysisWrite++] = analysisInput;

                if (analysisWrite >= fftSize)
                {
                    analyse (holdFrames);

                    std::memmove (analysis.data(), analysis.data() + hopSize,
                                  sizeof (float) * (size_t) (fftSize - hopSize));
                    analysisWrite = fftSize - hopSize;
                }
            }
        }

        int getActiveNotchCount() const noexcept
        {
            return activeCount.load (std::memory_order_relaxed);
        }

        float getDetectedFrequency() const noexcept
        {
            return detectedFrequency.load (std::memory_order_relaxed);
        }

        float getNotchFrequency (int index) const noexcept
        {
            if (index < 0 || index >= maxNotches)
                return 0.0f;

            const auto& notch = notches[(size_t) index];
            return notch.occupied ? notch.frequency : 0.0f;
        }

    private:
        struct Notch
        {
            std::array<waives::dsp::Biquad, maxChannels> biquads;
            float frequency = 0.0f;
            float mix = 0.0f;
            float target = 0.0f;
            int   ageFrames = 0;
            bool  occupied = false;
        };

        void advanceRamp (Notch& notch) noexcept
        {
            if (notch.mix < notch.target)
                notch.mix = std::min (notch.target, notch.mix + rampStep);
            else if (notch.mix > notch.target)
                notch.mix = std::max (notch.target, notch.mix - rampStep);
        }

        void analyse (int holdFrames) noexcept
        {
            for (auto& notch : notches)
            {
                if (! notch.occupied)
                    continue;

                if (++notch.ageFrames > holdFrames)
                    notch.target = 0.0f;

                if (notch.target <= 0.0f && notch.mix <= 1.0e-5f)
                    notch = Notch {};
            }

            std::fill (fftData.begin(), fftData.end(), 0.0f);

            for (int i = 0; i < fftSize; ++i)
                fftData[(size_t) i] = analysis[(size_t) i] * window[(size_t) i];

            fft->performFrequencyOnlyForwardTransform (fftData.data(), true);

            // Hann coherent gain is 0.5, so 4 / fftSize reads a full-scale
            // sine as 0 dBFS.
            const auto scale = 4.0f / (float) fftSize;

            for (int bin = 0; bin < numBins; ++bin)
                magnitudeDb[(size_t) bin] = juce::Decibels::gainToDecibels (fftData[(size_t) bin] * scale,
                                                                          -120.0f);

            const auto minBin = std::max (3, (int) std::ceil (40.0 * (double) fftSize / sampleRate));
            auto bestDb = -200.0f;
            auto bestBin = -1;

            for (int bin = minBin; bin < numBins - 3; ++bin)
            {
                const auto level = magnitudeDb[(size_t) bin];

                if (level < absoluteFloorDb)
                    continue;

                const auto isPeak = level > magnitudeDb[(size_t) bin - 1]
                                    && level > magnitudeDb[(size_t) bin - 2]
                                    && level > magnitudeDb[(size_t) bin + 1]
                                    && level > magnitudeDb[(size_t) bin + 2];

                if (! isPeak)
                    continue;

                auto sum = 0.0f;
                auto count = 0;

                for (auto other = bin - 12; other <= bin + 12; ++other)
                {
                    if (std::abs (other - bin) <= 2 || other < 1 || other >= numBins)
                        continue;

                    sum += magnitudeDb[(size_t) other];
                    ++count;
                }

                if (count <= 0)
                    continue;

                const auto localAverage = sum / (float) count;

                if (level - localAverage < sensitivityDb || level <= bestDb)
                    continue;

                bestDb = level;
                bestBin = bin;
            }

            if (bestBin < 0)
            {
                candidateFrames = 0;
                candidateFrequency = 0.0f;
                refreshActiveCount();
                return;
            }

            // A Hann peak sits between bins, and a notch that misses by half a
            // bin does not remove the howl.
            const auto before = magnitudeDb[(size_t) bestBin - 1];
            const auto centre = magnitudeDb[(size_t) bestBin];
            const auto after  = magnitudeDb[(size_t) bestBin + 1];
            const auto curvature = before - 2.0f * centre + after;

            auto offset = 0.0f;

            if (std::abs (curvature) > 1.0e-6f)
                offset = std::clamp (0.5f * (before - after) / curvature, -0.5f, 0.5f);

            const auto frequency = (float) ((bestBin + offset) * sampleRate / (double) fftSize);

            if (candidateFrames > 0
                && std::abs (std::log2 (frequency / candidateFrequency)) < 1.0f / 12.0f)
                ++candidateFrames;
            else
                candidateFrames = 1;

            candidateFrequency = frequency;

            if (candidateFrames >= confirmFrames)
            {
                addNotch (frequency);
                detectedFrequency.store (frequency, std::memory_order_relaxed);
            }

            refreshActiveCount();
        }

        void addNotch (float frequency) noexcept
        {
            for (auto& notch : notches)
            {
                if (! notch.occupied || notch.frequency <= 0.0f)
                    continue;

                if (std::abs (std::log2 (frequency / notch.frequency)) < 1.0f / 12.0f)
                {
                    notch.ageFrames = 0;
                    notch.target = depthMix;
                    return;
                }
            }

            Notch* slot = nullptr;

            for (int index = 0; index < notchLimit; ++index)
            {
                if (! notches[(size_t) index].occupied)
                {
                    slot = &notches[(size_t) index];
                    break;
                }
            }

            if (slot == nullptr)
            {
                for (int index = 0; index < notchLimit; ++index)
                {
                    auto& candidate = notches[(size_t) index];

                    if (slot == nullptr || candidate.ageFrames > slot->ageFrames)
                        slot = &candidate;
                }
            }

            if (slot == nullptr)
                return;

            slot->frequency = frequency;
            for (auto& biquad : slot->biquads)
            {
                biquad.setCoefficients (waives::dsp::notch (sampleRate, (double) frequency,
                                                            (double) notchQ));
                biquad.reset();
            }
            slot->mix = 0.0f;
            slot->target = depthMix;
            slot->ageFrames = 0;
            slot->occupied = true;
        }

        void refreshActiveCount() noexcept
        {
            auto count = 0;

            for (const auto& notch : notches)
                if (notch.occupied && (notch.mix > 1.0e-5f || notch.target > 0.0f))
                    ++count;

            activeCount.store (count, std::memory_order_relaxed);
        }

        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window, fftData, analysis, magnitudeDb;

        std::array<Notch, maxNotches> notches {};

        std::atomic<int>   activeCount { 0 };
        std::atomic<float> detectedFrequency { 0.0f };

        double sampleRate = 48000.0;
        float rampStep = 0.0f;
        float notchQ = 12.0f;
        float depthMix = 1.0f;
        float sensitivityDb = 15.0f;
        float holdSeconds = 2.0f;
        int notchLimit = 8;
        int analysisWrite = 0;
        int candidateFrames = 0;
        float candidateFrequency = 0.0f;
    };
}
