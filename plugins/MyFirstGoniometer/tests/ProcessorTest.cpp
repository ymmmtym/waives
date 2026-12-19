// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstring>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    std::unique_ptr<MyFirstGoniometerAudioProcessor> makeProcessor()
    {
        auto processor = std::make_unique<MyFirstGoniometerAudioProcessor>();
        processor->setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor->prepareToPlay (sampleRate, blockSize);
        return processor;
    }

    void setParameter (MyFirstGoniometerAudioProcessor& processor,
                       const char* id,
                       float plainValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (id);

        if (parameter == nullptr)
            return;

        parameter->setValueNotifyingHost (parameter->convertTo0to1 (plainValue));
    }

    /** Mono: both channels carry the same signal. */
    void fillMono (juce::AudioBuffer<float>& buffer, int blockIndex)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = 0.4f * std::sin (0.031f * (float) (i + blockIndex * buffer.getNumSamples()));
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, value);
        }
    }

    /** Fully inverted: the right channel is the left one negated. */
    void fillOutOfPhase (juce::AudioBuffer<float>& buffer, int blockIndex)
    {
        fillMono (buffer, blockIndex);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (1, i, -buffer.getSample (0, i));
    }

    bool bitIdentical (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            if (std::memcmp (a.getReadPointer (channel), b.getReadPointer (channel),
                             sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;

        return true;
    }

    void runBlocks (MyFirstGoniometerAudioProcessor& processor,
                    int blocks,
                    void (*fill) (juce::AudioBuffer<float>&, int))
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        for (int block = 0; block < blocks; ++block)
        {
            fill (buffer, block);
            processor.processBlock (buffer, midi);
        }
    }
}

int main()
{
    //==========================================================================
    // The meter must not touch the audio, so the output has to match the input
    // sample for sample.
    {
        auto processor = makeProcessor();

        juce::AudioBuffer<float> buffer (2, blockSize);
        fillWithSine (buffer);
        const auto expected = buffer;

        juce::MidiBuffer midi;
        processor->processBlock (buffer, midi);

        check (bitIdentical (buffer, expected), "audio passes through bit-exact");

        processor->processBlockBypassed (buffer, midi);

        check (bitIdentical (buffer, expected), "audio passes through bit-exact when the host bypasses");
    }

    //==========================================================================
    // Mono reads as fully correlated with no width.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::hold, 0.0f);

        runBlocks (*processor, 20, fillMono);

        check (processor->getCorrelation() > 0.99f, "mono correlation is +1");
        check (processor->getStereoWidthPercent() < 0.5f, "mono width is 0 %");
    }

    //==========================================================================
    // A fully inverted pair reads as fully anticorrelated with maximum width.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::hold, 0.0f);

        runBlocks (*processor, 20, fillOutOfPhase);

        check (processor->getCorrelation() < -0.99f, "inverted pair correlation is -1");
        check (processor->getStereoWidthPercent() > 99.5f, "inverted pair width is 100 %");
    }

    //==========================================================================
    // The scope's rotation: mono sits on the vertical axis, an inverted pair on
    // the horizontal one, and a hard-panned left signal on the -45 degree line.
    {
        auto processor = makeProcessor();

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        fillMono (buffer, 0);
        processor->processBlock (buffer, midi);

        std::vector<juce::Point<float>> points ((size_t) MyFirstGoniometerAudioProcessor::displayCapacity);
        const auto count = processor->pullDisplayPoints (points.data(), (int) points.size());

        check (count == blockSize, "every input sample reaches the scope");

        auto onAxis = true;

        for (int i = 0; i < count; ++i)
            onAxis = onAxis && std::abs (points[(size_t) i].x) < 1.0e-6f;

        check (onAxis, "mono plots on the vertical axis");

        auto sideOnly = true;

        for (int i = 0; i < count; ++i)
            sideOnly = sideOnly && std::abs (points[(size_t) i].y) < 1.0e-6f;

        check ( ! sideOnly, "mono has a mid component");

        fillOutOfPhase (buffer, 1);
        processor->processBlock (buffer, midi);

        const auto count2 = processor->pullDisplayPoints (points.data(), (int) points.size());

        auto midFree = true;

        for (int i = 0; i < count2; ++i)
            midFree = midFree && std::abs (points[(size_t) i].y) < 1.0e-6f;

        check (count2 > 0 && midFree, "an inverted pair plots on the horizontal axis");

        // Hard left: the right channel is silent, so side and mid are equal.
        for (int i = 0; i < blockSize; ++i)
            buffer.setSample (1, i, 0.0f);

        processor->processBlock (buffer, midi);

        const auto count3 = processor->pullDisplayPoints (points.data(), (int) points.size());
        auto onLeftDiagonal = count3 > 0;

        for (int i = 0; i < count3; ++i)
            onLeftDiagonal = onLeftDiagonal
                             && std::abs (points[(size_t) i].x - points[(size_t) i].y) < 1.0e-6f;

        check (onLeftDiagonal, "hard left plots on the L diagonal");
    }

    //==========================================================================
    // The scope only keeps what fits; the newest points win and nothing is left
    // behind for the next pull.
    {
        auto processor = makeProcessor();

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        fillMono (buffer, 0);
        processor->processBlock (buffer, midi);

        std::vector<juce::Point<float>> points (128);
        const auto count = processor->pullDisplayPoints (points.data(), (int) points.size());

        check (count == 128, "an overflowing pull is capped at the buffer size");
        check (processor->pullDisplayPoints (points.data(), (int) points.size()) == 0,
               "a pull drains the scope buffer");
    }

    //==========================================================================
    // Peak hold: a brief phase problem stays on the meter for the hold time,
    // then the marker falls back towards the current value.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::hold, 5.0f);

        runBlocks (*processor, 20, fillOutOfPhase);
        check (processor->getPeakCorrelation() < -0.95f, "peak captures the inverted passage");

        runBlocks (*processor, 200, fillMono);

        check (processor->getPeakCorrelation() < -0.95f,
               "peak stays put during the hold time");
        check (processor->getCorrelation() > 0.95f, "current correlation follows the signal");
    }

    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::hold, 0.0f);

        runBlocks (*processor, 20, fillOutOfPhase);
        runBlocks (*processor, 100, fillMono);

        check (processor->getPeakCorrelation() > 0.9f,
               "peak falls back to the current value once the hold expires");
    }

    //==========================================================================
    // Silence must not produce a NaN or a false reading.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::hold, 0.0f);

        juce::AudioBuffer<float> buffer (2, blockSize);
        buffer.clear();
        juce::MidiBuffer midi;

        for (int block = 0; block < 10; ++block)
            processor->processBlock (buffer, midi);

        const auto correlation = processor->getCorrelation();

        check (std::isfinite (correlation) && std::abs (correlation) < 1.0e-6f,
               "silence reports a finite zero correlation");
        check (processor->getStereoWidthPercent() < 0.5f, "silence reports 0 % width");
    }

    //==========================================================================
    // Mono buses still meter, and the sample rate / block size the host asked
    // for is what the meter reports.
    {
        auto processor = std::make_unique<MyFirstGoniometerAudioProcessor>();
        processor->setPlayConfigDetails (1, 1, 44100.0, 256);
        processor->prepareToPlay (44100.0, 256);

        juce::AudioBuffer<float> buffer (1, 256);
        juce::MidiBuffer midi;
        buffer.clear();

        for (int i = 0; i < 256; ++i)
            buffer.setSample (0, i, 0.5f * std::sin (0.05f * (float) i));

        processor->processBlock (buffer, midi);

        check (std::abs (processor->getCurrentSampleRate() - 44100.0) < 1.0e-9, "sample rate is reported");
        check (processor->getCurrentBlockSize() == 256, "block size is reported");
        check (processor->getCorrelation() > 0.99f, "a mono bus reads as correlated");
    }

    //==========================================================================
    // State round-trips through the parameter tree.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::zoom, 6.0f);
        setParameter (*processor, ParamIDs::hold, 3.0f);

        juce::MemoryBlock state;
        processor->getStateInformation (state);

        auto restored = makeProcessor();
        restored->setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored->getValueTreeState().getRawParameterValue (ParamIDs::zoom)->load() - 6.0f) < 1.0e-4f,
               "zoom survives a save and load");
        check (std::abs (restored->getValueTreeState().getRawParameterValue (ParamIDs::hold)->load() - 3.0f) < 1.0e-4f,
               "peak hold survives a save and load");
    }

    //==========================================================================
    // The decay and zoom settings are display only: they must not change the
    // audio or the measured correlation.
    {
        auto processor = makeProcessor();
        setParameter (*processor, ParamIDs::zoom, 18.0f);
        setParameter (*processor, ParamIDs::decay, 1500.0f);

        juce::AudioBuffer<float> buffer (2, blockSize);
        fillMono (buffer, 0);
        const auto expected = buffer;

        juce::MidiBuffer midi;
        processor->processBlock (buffer, midi);

        check (bitIdentical (buffer, expected), "zoom and decay do not alter the audio");
        check (processor->getCorrelation() > 0.99f, "zoom and decay do not alter the measurement");
    }

    if (failureCount() != 0)
    {
        std::printf ("%d check(s) failed\n", failureCount());
        return 1;
    }

    std::printf ("all checks passed\n");
    return 0;
}
