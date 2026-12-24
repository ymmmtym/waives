#include "PluginProcessor.h"

#include "TestUtilities.h"

#include <cmath>
#include <vector>

namespace
{
    constexpr double testSampleRate = 48000.0;
    constexpr int    testBlockSize  = 512;
    constexpr double sineAmplitude  = 1.0;
    constexpr double sineRms        = sineAmplitude / 1.4142135623730951;

    void setParameter (juce::AudioProcessorValueTreeState& apvts, const char* id, float value)
    {
        if (auto* parameter = apvts.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Level
    {
        double left  = 0.0;
        double right = 0.0;
    };

    /** Plays a sine through the real processBlock() and returns the RMS of each
        output channel once the smoothers and filters have settled. */
    Level measureSine (juce::AudioProcessor& processor, double frequency)
    {
        constexpr int settleBlocks  = 12;   // 6144 samples, far past the 20 ms smoothing
        constexpr int measureBlocks = 16;

        juce::AudioBuffer<float> buffer (2, testBlockSize);
        juce::MidiBuffer midi;

        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / testSampleRate;

        double sumLeft = 0.0;
        double sumRight = 0.0;
        long long sampleIndex = 0;

        for (int block = 0; block < settleBlocks + measureBlocks; ++block)
        {
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            {
                auto* samples = buffer.getWritePointer (channel);

                for (int i = 0; i < testBlockSize; ++i)
                    samples[i] = (float) (sineAmplitude * std::sin (increment * (double) (sampleIndex + i)));
            }

            sampleIndex += testBlockSize;

            processor.processBlock (buffer, midi);

            if (block < settleBlocks)
                continue;

            for (int i = 0; i < testBlockSize; ++i)
            {
                const auto left  = (double) buffer.getSample (0, i);
                const auto right = (double) buffer.getSample (1, i);

                sumLeft  += left * left;
                sumRight += right * right;
            }
        }

        const auto count = (double) (measureBlocks * testBlockSize);

        return { std::sqrt (sumLeft / count), std::sqrt (sumRight / count) };
    }

    void prepare (juce::AudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, testSampleRate, testBlockSize);
        processor.prepareToPlay (testSampleRate, testBlockSize);
    }

    void resetToCentre (MyFirstSpectralPanAudioProcessor& processor)
    {
        auto& apvts = processor.getValueTreeState();

        setParameter (apvts, ParamIDs::lowCrossover, 250.0f);
        setParameter (apvts, ParamIDs::highCrossover, 3000.0f);
        setParameter (apvts, ParamIDs::lowPan, 0.0f);
        setParameter (apvts, ParamIDs::midPan, 0.0f);
        setParameter (apvts, ParamIDs::highPan, 0.0f);
        setParameter (apvts, ParamIDs::output, 0.0f);
        setParameter (apvts, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    // -----------------------------------------------------------------------
    // Silence in, silence out.
    {
        MyFirstSpectralPanAudioProcessor processor;
        resetToCentre (processor);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, testBlockSize);
        buffer.clear();
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        auto silent = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = buffer.getSample (channel, i);
                silent = silent && std::isfinite (value) && std::abs (value) < 1.0e-9f;
            }

        waives::test::check (silent, "silence stays silent and finite");
    }

    // -----------------------------------------------------------------------
    // With every band centred the three Linkwitz-Riley bands recombine with a
    // flat magnitude (the sum is allpass), so the level is preserved.
    {
        MyFirstSpectralPanAudioProcessor processor;
        resetToCentre (processor);
        prepare (processor);

        const auto low  = measureSine (processor, 60.0);
        const auto mid  = measureSine (processor, 1000.0);
        const auto high = measureSine (processor, 12000.0);

        const auto flat = std::abs (low.left - sineRms) < 0.03 * sineRms
                          && std::abs (mid.left - sineRms) < 0.03 * sineRms
                          && std::abs (high.left - sineRms) < 0.03 * sineRms
                          && std::abs (low.right - sineRms) < 0.03 * sineRms
                          && std::abs (mid.right - sineRms) < 0.03 * sineRms
                          && std::abs (high.right - sineRms) < 0.03 * sineRms;

        waives::test::check (flat, "centred bands keep a flat magnitude across the spectrum");
    }

    // -----------------------------------------------------------------------
    // Each band follows its own pan control and only that control.
    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::lowPan, -1.0f);
        prepare (processor);

        const auto low = measureSine (processor, 60.0);

        waives::test::check (std::abs (low.left - sineRms) < 0.02 * sineRms,
                             "low band panned left keeps its level on the left");
        waives::test::check (low.right < 0.01 * sineRms,
                             "low band panned left is gone from the right");
    }

    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::highPan, 1.0f);
        prepare (processor);

        const auto high = measureSine (processor, 12000.0);

        waives::test::check (std::abs (high.right - sineRms) < 0.02 * sineRms,
                             "high band panned right keeps its level on the right");
        waives::test::check (high.left < 0.01 * sineRms,
                             "high band panned right is gone from the left");
    }

    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::midPan, -1.0f);
        prepare (processor);

        const auto mid = measureSine (processor, 1000.0);

        waives::test::check (std::abs (mid.left - sineRms) < 0.03 * sineRms,
                             "mid band panned left keeps its level on the left");
        waives::test::check (mid.right < 0.02 * sineRms,
                             "mid band panned left is gone from the right");
    }

    // -----------------------------------------------------------------------
    // A pan on one band must not move the others: a 60 Hz tone lives in the
    // low band, so panning the high band hard left changes nothing.
    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::highPan, -1.0f);
        prepare (processor);

        const auto low = measureSine (processor, 60.0);

        waives::test::check (std::abs (low.left - sineRms) < 0.02 * sineRms
                                 && std::abs (low.right - sineRms) < 0.02 * sineRms,
                             "panning the high band leaves the low band centred");
    }

    // -----------------------------------------------------------------------
    // Bypass, both routes.
    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::lowPan, -1.0f);
        setParameter (apvts, ParamIDs::highPan, 1.0f);
        setParameter (apvts, ParamIDs::bypass, 1.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, testBlockSize);
        juce::AudioBuffer<float> reference (2, testBlockSize);
        waives::test::fillWithSine (buffer);
        reference.makeCopyOf (buffer);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        waives::test::check (waives::test::buffersMatch (reference, buffer, 1.0e-6f),
                             "the bypass parameter is bit-exact");
    }

    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        setParameter (apvts, ParamIDs::lowPan, -1.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, testBlockSize);
        juce::MidiBuffer midi;

        // The wet/dry crossfade takes 20 ms, so let it settle before comparing.
        for (int block = 0; block < 4; ++block)
        {
            waives::test::fillWithSine (buffer);
            processor.processBlockBypassed (buffer, midi);
        }

        juce::AudioBuffer<float> reference (2, testBlockSize);
        waives::test::fillWithSine (buffer);
        reference.makeCopyOf (buffer);

        processor.processBlockBypassed (buffer, midi);

        waives::test::check (waives::test::buffersMatch (reference, buffer, 1.0e-6f),
                             "host bypass settles to a bit-exact pass-through");
    }

    // -----------------------------------------------------------------------
    // Mono in / mono out is a supported layout.
    {
        MyFirstSpectralPanAudioProcessor processor;
        resetToCentre (processor);

        const auto layout = waives::test::makeLayout (juce::AudioChannelSet::mono(),
                                                      juce::AudioChannelSet::mono());
        waives::test::check (processor.setBusesLayout (layout), "mono in / mono out is accepted");
        waives::test::check (! processor.setBusesLayout (
                                 waives::test::makeLayout (juce::AudioChannelSet::stereo(),
                                                           juce::AudioChannelSet::mono())),
                             "a stereo to mono layout is rejected");

        processor.setPlayConfigDetails (1, 1, testSampleRate, testBlockSize);
        processor.prepareToPlay (testSampleRate, testBlockSize);

        juce::AudioBuffer<float> buffer (1, testBlockSize);
        waives::test::fillWithSine (buffer, 440.0, testSampleRate);
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        auto finite = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            finite = finite && std::isfinite (buffer.getSample (0, i));

        waives::test::check (finite, "mono processing stays finite");
    }

    // -----------------------------------------------------------------------
    // Sweeping the crossovers while audio runs must not blow up: the sections
    // are reset on every change.
    {
        MyFirstSpectralPanAudioProcessor processor;
        auto& apvts = processor.getValueTreeState();

        resetToCentre (processor);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, testBlockSize);
        juce::MidiBuffer midi;

        auto bounded = true;

        for (int block = 0; block < 40; ++block)
        {
            const auto position = (float) block / 39.0f;
            setParameter (apvts, ParamIDs::lowCrossover, 60.0f + 740.0f * position);
            setParameter (apvts, ParamIDs::highCrossover, 1000.0f + 11000.0f * position);
            setParameter (apvts, ParamIDs::midPan, -1.0f + 2.0f * position);

            waives::test::fillWithSine (buffer, 200.0, testSampleRate);
            processor.processBlock (buffer, midi);

            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                {
                    const auto value = buffer.getSample (channel, i);
                    bounded = bounded && std::isfinite (value) && std::abs (value) < 4.0f;
                }
        }

        waives::test::check (bounded, "crossover sweeps stay finite and bounded");
    }

    return waives::test::report();
}
