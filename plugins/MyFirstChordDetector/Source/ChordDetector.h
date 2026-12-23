#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>

/** Turns audio into a twelve-bin chroma vector and matches it against chord
    templates.

    The split matters: push() runs on the audio thread and only writes samples
    into a fixed ring buffer (no locks, no allocation), while analyse() runs on
    the message thread and does the windowing, the FFT and the mapping from
    frequency to pitch class. A 16384-point transform is 2.9 Hz per bin at
    48 kHz, fine enough to keep a semitone clear of its neighbours across the
    range a chord lives in.
*/
namespace waives::chord
{
    inline constexpr int fftOrder = 14;
    inline constexpr int fftSize  = 1 << fftOrder;
    inline constexpr int numBins  = fftSize / 2;
    inline constexpr int numPitchClasses = 12;

    struct Chord
    {
        int root = -1;        // pitch class, 0 = C; -1 means "no chord"
        bool minor = false;
        float score = 0.0f;   // share of the spectrum that matches the template
    };

    inline juce::String pitchClassName (int pitchClass)
    {
        static const char* const names[numPitchClasses] = { "C", "C#", "D", "D#", "E", "F",
                                                           "F#", "G", "G#", "A", "A#", "B" };

        if (pitchClass < 0 || pitchClass >= numPitchClasses)
            return "-";

        return names[pitchClass];
    }

    inline juce::String chordName (const Chord& chord)
    {
        if (chord.root < 0)
            return "-";

        return pitchClassName (chord.root) + (chord.minor ? "m" : "");
    }

    /** Chooses the triad whose three notes are both present and dominant.

        Two factors multiply: how much of the chroma energy fits the template
        (a pure triad is near 1, noise 3/12) and how evenly the three notes
        share that energy (a single note is 1/3, its fifth without the third
        about 2/3). Either alone leaves a bare note or a power chord looking
        like a chord, so the score is their product.
    */
    inline Chord detect (const std::array<float, numPitchClasses>& chroma,
                         float minimumScore) noexcept
    {
        float total = 0.0f;
        float peak = 0.0f;

        for (auto value : chroma)
        {
            total += value;
            peak = std::max (peak, value);
        }

        if (! (total > 1.0e-9f) || ! (peak > 1.0e-9f))
            return {};

        Chord best;
        float bestScore = 0.0f;

        for (int root = 0; root < numPitchClasses; ++root)
        {
            for (int quality = 0; quality < 2; ++quality)
            {
                const auto third = quality == 0 ? 4 : 3;
                const auto energy = chroma[(size_t) root]
                                    + chroma[(size_t) ((root + third) % numPitchClasses)]
                                    + chroma[(size_t) ((root + 7) % numPitchClasses)];

                const auto score = (energy / total) * (energy / (3.0f * peak));

                if (score > bestScore)
                {
                    bestScore = score;
                    best = { root, quality == 1, score };
                }
            }
        }

        if (bestScore < minimumScore)
            return {};

        return best;
    }

    class Detector
    {
    public:
        Detector()
        {
            // Hann: low sidelobes, so a semitone apart does not bleed into its
            // neighbour and invent a third.
            for (int i = 0; i < fftSize; ++i)
                window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi
                                                             * (float) i / (float) (fftSize - 1));
        }

        /** Audio thread. Averages the channels into the ring buffer. */
        void push (const juce::AudioBuffer<float>& buffer, int start, int length, int channels) noexcept
        {
            if (length <= 0 || channels <= 0)
                return;

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            fifo.prepareToWrite (length, start1, size1, start2, size2);

            const auto write = [this, &buffer, start, channels] (int offset, int count, int destination)
            {
                for (int i = 0; i < count; ++i)
                {
                    float sum = 0.0f;

                    for (int channel = 0; channel < channels; ++channel)
                        sum += buffer.getSample (channel, start + offset + i);

                    ring[(size_t) (destination + i)] = sum / (float) channels;
                }
            };

            write (0, size1, start1);

            if (size2 > 0)
                write (size1, size2, start2);

            // A block larger than the free space drops its tail rather than
            // blocking; the next block catches up.
            fifo.finishedWrite (size1 + size2);
        }

        /** Message thread. False until a full window has arrived. */
        bool analyse (std::array<float, numPitchClasses>& chroma, double sampleRate)
        {
            if (sampleRate <= 0.0 || fifo.getNumReady() < fftSize)
                return false;

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            fifo.prepareToRead (fftSize, start1, size1, start2, size2);

            int index = 0;

            for (int i = 0; i < size1; ++i)
                samples[(size_t) index++] = ring[(size_t) (start1 + i)];

            for (int i = 0; i < size2; ++i)
                samples[(size_t) index++] = ring[(size_t) (start2 + i)];

            fifo.finishedRead (size1 + size2);

            for (int i = 0; i < fftSize; ++i)
                fftData[(size_t) i] = samples[(size_t) i] * window[(size_t) i];

            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);

            fft.performFrequencyOnlyForwardTransform (fftData.data());

            chroma.fill (0.0f);

            for (int bin = 1; bin < numBins; ++bin)
            {
                const auto frequency = (double) bin * sampleRate / (double) fftSize;

                if (frequency < lowestFrequency || frequency > highestFrequency)
                    continue;

                const auto midi = 69.0 + 12.0 * std::log2 (frequency / 440.0);
                const auto pitchClass = (((int) std::lround (midi)) % numPitchClasses
                                         + numPitchClasses) % numPitchClasses;

                chroma[(size_t) pitchClass] += fftData[(size_t) bin];
            }

            return true;
        }

        /** Drops any buffered audio, e.g. when the host re-prepares. */
        void reset() noexcept
        {
            fifo.reset();
            ring.fill (0.0f);
            samples.fill (0.0f);
        }

    private:
        static constexpr int ringSize = 4 * fftSize;

        // Below this the bins are wider than a semitone; above it a chord's
        // upper partials add nothing but level.
        static constexpr double lowestFrequency  = 100.0;
        static constexpr double highestFrequency = 4000.0;

        juce::AbstractFifo fifo { ringSize };
        std::array<float, ringSize> ring {};

        juce::dsp::FFT fft { fftOrder };
        std::array<float, 2 * fftSize> fftData {};
        std::array<float, fftSize> window {};
        std::array<float, fftSize> samples {};
    };
}
