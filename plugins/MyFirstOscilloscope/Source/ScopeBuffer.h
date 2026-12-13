#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

/** Lock-free sample history for the editor's waveform display.

    push() runs on the audio thread and only writes into a fixed ring. The
    message thread snapshots the write position and copies backwards, so the
    display never blocks the audio thread and never allocates. A reader that
    falls more than one ring behind loses old samples, which is what a scope
    wants anyway.
*/
namespace waives::scope
{
    enum class ChannelMode
    {
        left = 0,
        right,
        mid,
        side
    };

    inline constexpr int ringSize  = 1 << 16;
    inline constexpr int maxWindow = 1 << 14;

    class ScopeBuffer
    {
    public:
        void reset() noexcept
        {
            ring.fill (0.0f);
            writePosition.store (0, std::memory_order_release);
        }

        /** Audio thread. */
        void push (const juce::AudioBuffer<float>& buffer, int start, int length,
                   ChannelMode mode) noexcept
        {
            const auto channels = buffer.getNumChannels();

            if (length <= 0 || channels <= 0 || start < 0)
                return;

            const auto position = writePosition.load (std::memory_order_relaxed);
            const auto* left  = buffer.getReadPointer (0);
            const auto* right = channels > 1 ? buffer.getReadPointer (1) : left;

            for (int i = 0; i < length; ++i)
            {
                const auto index = start + i;
                float sample = 0.0f;

                switch (mode)
                {
                    case ChannelMode::left:  sample = left[index]; break;
                    case ChannelMode::right: sample = right[index]; break;
                    case ChannelMode::mid:   sample = 0.5f * (left[index] + right[index]); break;
                    case ChannelMode::side:  sample = 0.5f * (left[index] - right[index]); break;
                }

                ring[(size_t) ((position + i) & (ringSize - 1))] = sample;
            }

            writePosition.store (position + length, std::memory_order_release);
        }

        /** Message thread. Copies a window that starts on the freshest trigger
            crossing. Returns false when there is not enough history yet, or
            when the trigger never fired and auto-trigger is off. */
        bool pullWindow (float* destination, int windowSize, float triggerLevel,
                         bool risingEdge, bool autoTrigger) noexcept
        {
            if (destination == nullptr || windowSize <= 0 || windowSize > maxWindow)
                return false;

            const auto position = writePosition.load (std::memory_order_acquire);
            const auto available = (int) std::min<std::int64_t> (position, ringSize);

            if (available < windowSize)
                return false;

            // Search the same span again behind the window so a crossing can be
            // aligned without cutting the window short.
            const auto searchLength = std::min (windowSize, available - windowSize);
            const auto total = windowSize + searchLength;
            const auto first = position - total;

            for (int i = 0; i < total; ++i)
                scratch[(size_t) i] = ring[(size_t) ((first + i) & (ringSize - 1))];

            int triggerIndex = -1;

            for (int i = searchLength; i >= 1; --i)
            {
                const auto previous = scratch[(size_t) (i - 1)];
                const auto current  = scratch[(size_t) i];
                const auto crossed  = risingEdge
                                          ? (previous < triggerLevel && current >= triggerLevel)
                                          : (previous > triggerLevel && current <= triggerLevel);

                if (crossed)
                {
                    triggerIndex = i;
                    break;
                }
            }

            if (triggerIndex < 0)
            {
                if (! autoTrigger)
                    return false;

                triggerIndex = searchLength;
            }

            std::copy_n (scratch.begin() + triggerIndex, windowSize, destination);
            return true;
        }

        std::int64_t getWritePosition() const noexcept
        {
            return writePosition.load (std::memory_order_acquire);
        }

    private:
        std::array<float, ringSize> ring {};
        std::array<float, 2 * maxWindow> scratch {};
        std::atomic<std::int64_t> writePosition { 0 };
    };
}
