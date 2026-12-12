#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

/** Waveform history for the oscilloscope editor.

    push() runs on the audio thread: it only copies samples into a fixed ring
    buffer and advances an atomic write counter, so there is no allocation,
    locking or callback. pull() runs on the message thread, copies the newest
    window into a separate display buffer and aligns it to a rising trigger
    crossing so the trace stops sliding across the screen.
*/
namespace waives::scope
{
    inline constexpr int numChannels = 2;

    // 32768 frames is 170 ms at 192 kHz, comfortably more than the longest
    // timebase, and a power of two so the wrap is a mask.
    inline constexpr int ringSize = 1 << 15;
    inline constexpr int maxDisplayFrames = ringSize;

    class Scope
    {
    public:
        void reset() noexcept
        {
            for (auto& channel : ring)
                channel.fill (0.0f);

            for (auto& channel : display)
                channel.fill (0.0f);

            written.store (0, std::memory_order_relaxed);
            displayFrames = 0;
        }

        /** Audio thread. A block longer than the ring keeps only its tail. */
        void push (const juce::AudioBuffer<float>& buffer, int start, int length) noexcept
        {
            const auto sourceChannels = juce::jmin (buffer.getNumChannels(), numChannels);

            if (length <= 0 || sourceChannels <= 0)
                return;

            if (length > ringSize)
            {
                start += length - ringSize;
                length = ringSize;
            }

            const auto base = written.load (std::memory_order_relaxed);

            for (int i = 0; i < length; ++i)
            {
                const auto position = (int) ((base + i) & (ringSize - 1));

                for (int channel = 0; channel < numChannels; ++channel)
                    ring[(size_t) channel][(size_t) position] =
                        buffer.getSample (juce::jmin (channel, sourceChannels - 1), start + i);
            }

            written.store (base + length, std::memory_order_relaxed);
        }

        /** Message thread. Returns the number of frames copied into the display. */
        int pull (int numFrames, float triggerLevel) noexcept
        {
            const auto total = written.load (std::memory_order_relaxed);
            const auto available = (int) juce::jmin<int64_t> (total, ringSize);
            const auto count = juce::jlimit (0, maxDisplayFrames,
                                             juce::jmin (numFrames, available));

            if (count <= 0)
            {
                displayFrames = 0;
                return 0;
            }

            const auto first = total - count;

            for (int channel = 0; channel < numChannels; ++channel)
                for (int i = 0; i < count; ++i)
                    display[(size_t) channel][(size_t) i] =
                        ring[(size_t) channel][(size_t) ((first + i) & (ringSize - 1))];

            displayFrames = count;
            alignToTrigger (triggerLevel);
            return displayFrames;
        }

        int getDisplayFrames() const noexcept { return displayFrames; }

        const float* getChannelData (int channel) const noexcept
        {
            return display[(size_t) juce::jlimit (0, numChannels - 1, channel)].data();
        }

        static constexpr int getRingSize() noexcept { return ringSize; }

    private:
        void alignToTrigger (float level) noexcept
        {
            const auto* trigger = display[0].data();
            const auto search = displayFrames / 2;
            int offset = 0;

            for (int i = 1; i < search; ++i)
            {
                if (trigger[i - 1] < level && trigger[i] >= level)
                {
                    offset = i;
                    break;
                }
            }

            if (offset <= 0)
                return;

            for (auto& channel : display)
                std::rotate (channel.begin(),
                             channel.begin() + offset,
                             channel.begin() + displayFrames);
        }

        std::array<std::array<float, ringSize>, numChannels> ring {};
        std::array<std::array<float, maxDisplayFrames>, numChannels> display {};
        std::atomic<int64_t> written { 0 };
        int displayFrames = 0;
    };
}
