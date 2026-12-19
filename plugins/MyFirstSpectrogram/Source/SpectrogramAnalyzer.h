#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>

/** Turns the signal into a stream of short-time spectra for the waterfall.

    push() runs on the audio thread and only writes into a fixed ring buffer
    (no locks, no allocation). pullFrame() runs on the message thread, slides a
    Hann-windowed frame forward by half its length and transforms it. The 50 %
    overlap is what makes the time axis read smoothly instead of in steps.

    A 2048-point transform is 23 Hz per bin at 48 kHz, fine enough to tell two
    resonances apart while still giving about 47 frames per second.
*/
namespace waives::spectrogram
{
    inline constexpr int fftOrder = 11;
    inline constexpr int fftSize  = 1 << fftOrder;
    inline constexpr int numBins  = fftSize / 2;
    inline constexpr int hopSize  = fftSize / 2;

    class Analyzer
    {
    public:
        Analyzer()
        {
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

            // A block larger than the free space drops its tail instead of
            // blocking; the next block catches up.
            fifo.finishedWrite (size1 + size2);
        }

        /** Message thread. False until a whole hop of new audio has arrived. */
        bool pullFrame (std::array<float, numBins>& binsDb)
        {
            if (fifo.getNumReady() < hopSize)
                return false;

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            fifo.prepareToRead (hopSize, start1, size1, start2, size2);

            int index = 0;

            for (int i = 0; i < size1; ++i)
                hop[(size_t) index++] = ring[(size_t) (start1 + i)];

            for (int i = 0; i < size2; ++i)
                hop[(size_t) index++] = ring[(size_t) (start2 + i)];

            fifo.finishedRead (size1 + size2);

            // Slide the analysis window forward by one hop.
            std::copy (samples.begin() + hopSize, samples.end(), samples.begin());
            std::copy (hop.begin(), hop.begin() + hopSize, samples.end() - hopSize);

            for (int i = 0; i < fftSize; ++i)
                fftData[(size_t) i] = samples[(size_t) i] * window[(size_t) i];

            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);

            fft.performFrequencyOnlyForwardTransform (fftData.data());

            // A full-scale sine has a Hann-weighted magnitude of fftSize / 4,
            // so this makes it read 0 dB.
            constexpr float normalise = 4.0f / (float) fftSize;

            for (int i = 0; i < numBins; ++i)
                binsDb[(size_t) i] = juce::Decibels::gainToDecibels (fftData[(size_t) i] * normalise,
                                                                    minimumDb);

            return true;
        }

        /** Drops any buffered audio, e.g. when the host re-prepares. */
        void reset() noexcept
        {
            fifo.reset();
            ring.fill (0.0f);
            samples.fill (0.0f);
            hop.fill (0.0f);
        }

        /** The display treats everything at or below this as silence. */
        static constexpr float minimumDb = -96.0f;

    private:
        static constexpr int ringSize = 4 * fftSize;

        juce::AbstractFifo fifo { ringSize };
        std::array<float, ringSize> ring {};
        std::array<float, hopSize> hop {};
        std::array<float, fftSize> samples {};

        juce::dsp::FFT fft { fftOrder };
        std::array<float, 2 * fftSize> fftData {};
        std::array<float, fftSize> window {};
    };
}
