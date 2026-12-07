#pragma once

// Look-ahead click repair. A click is a sample that jumps far above the recent
// peak and is followed by a quiet sample within a short window; deciding that
// needs the samples after the click, so the whole path runs through a fixed
// delay. The delay is what makes the repair a linear ramp between the last
// clean sample and the first one after the damaged region.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace waives::declicker
{
    class ClickRepairer
    {
    public:
        // Reported to the host as latency: 80 samples is 1.7 ms at 48 kHz.
        static constexpr int latencySamples = 80;
        static constexpr int maxRepairLength = 32;

        void prepare (int numChannels)
        {
            states.assign ((size_t) std::max (1, numChannels), Channel {});
            reset();
        }

        void reset() noexcept
        {
            for (auto& state : states)
            {
                state.ring.fill (0.0f);
                state.dry.fill (0.0f);
                state.level.fill (0.0f);
            }

            position = 0;
            repairedCount.store (0, std::memory_order_relaxed);
        }

        void setThresholdDb (float decibels) noexcept
        {
            jumpFactor = std::pow (10.0f, std::max (0.0f, decibels) * 0.05f);
        }

        void setMaxLength (int samples) noexcept
        {
            repairLength = std::clamp (samples, 1, maxRepairLength);
        }

        /** Writes the mixed output back into channels[channel][sampleIndex].
            mix and wet are per-sample gains, so the caller can smooth them. */
        void processFrame (float* const* channels, int numChannels, int sampleIndex,
                           float mix, float wet) noexcept
        {
            const auto slot = (int) (position & (std::int64_t) (ringSize - 1));

            for (int channel = 0; channel < numChannels; ++channel)
            {
                if ((size_t) channel >= states.size())
                    continue;

                auto& state = states[(size_t) channel];
                const auto input = channels[channel][sampleIndex];

                state.ring[(size_t) slot] = input;
                state.level[(size_t) slot] = std::abs (input);
                state.dry[(size_t) slot] = input;

                if (position >= (std::int64_t) detectionLag)
                    detect (state, (int) ((position - detectionLag) & (ringSize - 1)));

                const auto outputIndex = position - latencySamples;

                if (outputIndex < 0)
                {
                    channels[channel][sampleIndex] = 0.0f;
                    continue;
                }

                const auto dry = state.dry[(size_t) (outputIndex & (ringSize - 1))];
                const auto repaired = state.ring[(size_t) (outputIndex & (ringSize - 1))];

                channels[channel][sampleIndex] = dry + mix * wet * (repaired - dry);
            }

            ++position;
        }

        std::int64_t getRepairedCount() const noexcept
        {
            return repairedCount.load (std::memory_order_relaxed);
        }

    private:
        static constexpr int ringSize = 128;   // power of two, longer than latency
        static constexpr int detectionLag = 40;
        static constexpr int quietSettle = 4;
        static constexpr int levelWindow = 64;
        static constexpr float absoluteFloor = 1.0e-4f;   // -80 dBFS

        struct Channel
        {
            std::array<float, ringSize> ring {};
            std::array<float, ringSize> dry {};
            std::array<float, ringSize> level {};
        };

        void detect (Channel& state, int slot) noexcept
        {
            // The reference is the loudest of the samples just before the one
            // under test. A peak hold would need a decay that either trips on a
            // bass cycle or lets a click raise its own threshold; a window is
            // the same at every frequency and never sees the sample it judges.
            auto reference = 0.0f;

            for (int back = 1; back <= levelWindow; ++back)
                reference = std::max (reference,
                                      state.level[(size_t) ((slot + ringSize - back) & (ringSize - 1))]);

            const auto threshold = std::max (reference * jumpFactor, absoluteFloor);

            if (std::abs (state.ring[(size_t) slot]) <= threshold)
                return;

            auto end = slot;
            auto length = 1;

            // The sample after the region is the anchor for the ramp. If the
            // signal is still above the threshold at the length limit, the
            // region is an attack rather than a click and is left alone.
            while (std::abs (state.ring[(size_t) ((end + 1) & (ringSize - 1))]) > threshold)
            {
                if (length >= repairLength)
                    return;

                end = (end + 1) & (ringSize - 1);
                ++length;
            }

            // A note that starts from silence looks like a click from the left
            // but is followed by more signal, so the quiet stretch has to last.
            for (int settle = 2; settle <= quietSettle + 1; ++settle)
                if (std::abs (state.ring[(size_t) ((end + settle) & (ringSize - 1))]) > threshold)
                    return;

            const auto left = state.ring[(size_t) ((slot + ringSize - 1) & (ringSize - 1))];
            const auto right = state.ring[(size_t) ((end + 1) & (ringSize - 1))];
            const auto span = (float) (length + 1);

            for (int index = 0; index < length; ++index)
            {
                const auto target = (slot + index) & (ringSize - 1);
                state.ring[(size_t) target] = left + (right - left) * (float) (index + 1) / span;
            }

            ++repairedCount;
        }

        std::vector<Channel> states;
        std::int64_t position = 0;
        std::atomic<std::int64_t> repairedCount { 0 };
        float jumpFactor = 3.1623f;   // 10 dB
        int repairLength = 8;
    };
}
