#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "WaivesDsp.h"

#include <array>
#include <vector>

// Fixed-pool granular engine. prepare() is the only place that allocates: a
// two-second ring per channel, a Hann window table and a grain pool big enough
// for the densest setting, so process() never touches the heap.
namespace waives::granular
{
    class Engine
    {
    public:
        // 60 grains/s at 300 ms is 18 grains per channel; the pool holds far
        // more than that so a grain is never stolen mid-window.
        static constexpr int maxGrains = 192;
        static constexpr int windowTableSize = 2049;

        void prepare (double newSampleRate, int numChannels, double ringSeconds = 2.0);
        void reset() noexcept;

        /** Grain parameters are read when a grain is spawned, so a change never
            cuts a grain that is already playing. */
        void setParameters (float sizeMs, float densityHz,
                            float pitchSemitones, float spread) noexcept;

        /** Fills wet with the grain cloud for input[startSample, +numSamples). */
        void process (const juce::AudioBuffer<float>& input, int startSample,
                      int numSamples, juce::AudioBuffer<float>& wet) noexcept;

        double getSampleRate() const noexcept { return sampleRate; }
        int getNumChannels() const noexcept { return numChannels; }

    private:
        struct Grain
        {
            int channel = 0;
            int length = 0;
            int age = 0;
            double position = 0.0;
            double increment = 1.0;
            float gain = 0.0f;
        };

        void spawnGrain (int channel, double startOffset, int lengthSamples,
                         float gain) noexcept;

        float readRing (int channel, double position) const noexcept;
        float windowAt (float phase) const noexcept;

        std::vector<float> ring;
        std::vector<float> windowTable;
        std::array<Grain, maxGrains> grains {};
        std::array<waives::dsp::Noise, 2> noise {};

        int numChannels = 0;
        int capacity = 0;
        int writeIndex = 0;
        int nextGrain = 0;
        double sampleRate = 0.0;
        double samplesUntilNextGrain = 0.0;

        float grainSizeMs = 120.0f;
        float densityHz = 12.0f;
        float pitchSemitones = 0.0f;
        float spread = 0.5f;
    };
}
