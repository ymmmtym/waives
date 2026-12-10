#include "GranularEngine.h"

#include <algorithm>
#include <cmath>

namespace waives::granular
{
    namespace
    {
        constexpr double twoPi = 6.283185307179586476925287;
    }

    void Engine::prepare (double newSampleRate, int channels, double ringSeconds)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        numChannels = std::clamp (channels, 1, 2);
        capacity = std::max (1024, (int) std::lround (sampleRate * ringSeconds));

        ring.assign ((size_t) capacity * (size_t) numChannels, 0.0f);

        windowTable.resize (windowTableSize);

        for (int index = 0; index < windowTableSize; ++index)
        {
            const auto phase = (double) index / (double) (windowTableSize - 1);
            windowTable[(size_t) index] = (float) (0.5 - 0.5 * std::cos (twoPi * phase));
        }

        // Fixed seeds: the texture is repeatable, which is what the headless
        // tests rely on.
        noise[0].seed (0x1234567u);
        noise[1].seed (0x89abcdefu);

        reset();
    }

    void Engine::reset() noexcept
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        grains.fill ({});
        writeIndex = 0;
        nextGrain = 0;
        samplesUntilNextGrain = 0.0;
    }

    void Engine::setParameters (float sizeMs, float density, float semitones,
                                float stereoSpread) noexcept
    {
        grainSizeMs = std::clamp (sizeMs, 10.0f, 300.0f);
        densityHz = std::clamp (density, 1.0f, 60.0f);
        pitchSemitones = std::clamp (semitones, -12.0f, 12.0f);
        spread = std::clamp (stereoSpread, 0.0f, 1.0f);
    }

    float Engine::windowAt (float phase) const noexcept
    {
        const auto index = std::clamp (phase, 0.0f, 1.0f) * (float) (windowTableSize - 1);
        const auto whole = (int) index;
        const auto fraction = index - (float) whole;
        const auto a = windowTable[(size_t) whole];
        const auto b = windowTable[(size_t) std::min (whole + 1, windowTableSize - 1)];

        return a + fraction * (b - a);
    }

    float Engine::readRing (int channel, double position) const noexcept
    {
        auto wrapped = position;

        while (wrapped >= (double) capacity)
            wrapped -= (double) capacity;

        while (wrapped < 0.0)
            wrapped += (double) capacity;

        const auto whole = (int) wrapped;
        const auto fraction = (float) (wrapped - (double) whole);
        const auto next = whole + 1 < capacity ? whole + 1 : 0;
        const auto* line = ring.data() + (size_t) channel * (size_t) capacity;

        return line[whole] + fraction * (line[next] - line[whole]);
    }

    void Engine::spawnGrain (int channel, double startOffset, int lengthSamples,
                             float gain) noexcept
    {
        auto& grain = grains[(size_t) nextGrain];
        nextGrain = (nextGrain + 1) % maxGrains;

        auto position = (double) writeIndex - startOffset;

        while (position < 0.0)
            position += (double) capacity;

        grain.channel = channel;
        grain.length = lengthSamples;
        grain.age = 0;
        grain.position = position;
        grain.increment = std::pow (2.0, (double) pitchSemitones / 12.0);
        grain.gain = gain;
    }

    void Engine::process (const juce::AudioBuffer<float>& input, int startSample,
                          int numSamples, juce::AudioBuffer<float>& wet) noexcept
    {
        wet.clear();

        if (capacity <= 0 || numSamples <= 0 || numChannels <= 0)
            return;

        const auto channels = std::min ({ numChannels, input.getNumChannels(),
                                          wet.getNumChannels() });

        if (channels <= 0)
            return;

        const auto length = std::clamp ((int) std::lround ((double) grainSizeMs * 0.001 * sampleRate),
                                        32, std::max (32, capacity / 2));
        const auto increment = std::pow (2.0, (double) pitchSemitones / 12.0);
        const auto overlap = std::max (1.0f, densityHz * (float) length / (float) sampleRate);
        const auto grainGain = 1.0f / std::sqrt (overlap);
        const auto interval = sampleRate / (double) std::max (1.0f, densityHz);

        // A grain reads forward from its start, so it must start at least
        // length * increment behind the write head to stay inside recorded
        // material. Everything older than that is fair game as texture.
        const auto minimumOffset = (double) length * increment + 2.0;
        const auto maximumOffset = std::max (minimumOffset,
                                             (double) capacity - (double) length * increment - 4.0);
        const auto randomRange = std::max (0.0, maximumOffset - minimumOffset);

        for (int sample = 0; sample < numSamples; ++sample)
        {
            for (int channel = 0; channel < channels; ++channel)
                ring[(size_t) channel * (size_t) capacity + (size_t) writeIndex]
                    = input.getSample (channel, startSample + sample);

            if (samplesUntilNextGrain <= 0.0)
            {
                const auto jitterLeft = 0.5 * ((double) noise[0].next() + 1.0) * randomRange;
                const auto jitterRight = 0.5 * ((double) noise[1].next() + 1.0) * randomRange;

                // spread 0 makes both channels read the same material (mono
                // image); spread 1 decorrelates them completely.
                const auto rightJitter = jitterLeft + (double) spread * (jitterRight - jitterLeft);

                spawnGrain (0, minimumOffset + jitterLeft, length, grainGain);

                if (channels > 1)
                    spawnGrain (1, minimumOffset + rightJitter, length, grainGain);

                samplesUntilNextGrain += interval;
            }

            samplesUntilNextGrain -= 1.0;

            float wetLeft = 0.0f;
            float wetRight = 0.0f;

            for (auto& grain : grains)
            {
                if (grain.length <= 0 || grain.age >= grain.length)
                    continue;

                const auto phase = (float) grain.age / (float) grain.length;
                const auto value = readRing (grain.channel, grain.position)
                                   * windowAt (phase) * grain.gain;

                if (grain.channel == 0)
                    wetLeft += value;
                else
                    wetRight += value;

                grain.position += grain.increment;

                if (++grain.age >= grain.length)
                    grain.length = 0;
            }

            wet.setSample (0, sample, wetLeft);

            if (channels > 1)
                wet.setSample (1, sample, wetRight);

            if (++writeIndex >= capacity)
                writeIndex = 0;
        }
    }
}
