#include "PluginProcessor.h"

#include "TestUtilities.h"

namespace
{
    class TestPlayHead final : public juce::AudioPlayHead
    {
    public:
        juce::Optional<PositionInfo> getPosition() const override
        {
            if (! hasPosition)
                return {};

            PositionInfo info;
            info.setBpm (bpm);
            info.setPpqPosition (ppq);
            info.setIsPlaying (isPlaying);
            return info;
        }

        double bpm = 120.0;
        double ppq = 0.0;
        bool isPlaying = true;
        bool hasPosition = true;
    };

    void setValue (juce::AudioProcessorValueTreeState& apvts, const char* id, float value)
    {
        if (auto* parameter = apvts.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void setAllSteps (juce::AudioProcessorValueTreeState& apvts, bool open)
    {
        for (int step = 1; step <= ParamIDs::maxSteps; ++step)
            setValue (apvts, ParamIDs::stepId (step).toRawUTF8(), open ? 1.0f : 0.0f);
    }

    /** Fills every chunk with `value`, processes it and returns the last output
        sample, which is what the envelope assertions look at. */
    float runConstant (juce::AudioProcessor& processor, juce::AudioBuffer<float>& buffer,
                       int numSamples, float value)
    {
        float last = 0.0f;
        int done = 0;

        while (done < numSamples)
        {
            const auto chunk = juce::jmin (buffer.getNumSamples(), numSamples - done);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), 0, chunk);

            for (int channel = 0; channel < view.getNumChannels(); ++channel)
                juce::FloatVectorOperations::fill (view.getWritePointer (channel), value, chunk);

            juce::MidiBuffer midi;
            processor.processBlock (view, midi);

            last = view.getSample (0, chunk - 1);
            done += chunk;
        }

        return last;
    }
}

int main()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    MyFirstTranceGateAudioProcessor processor;
    TestPlayHead playHead;
    processor.setPlayHead (&playHead);
    processor.prepareToPlay (sampleRate, blockSize);

    auto& apvts = processor.getValueTreeState();

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::AudioBuffer<float> reference (2, blockSize);

    //--------------------------------------------------------------------------
    // Depth 0 % must be a bit-exact pass-through.
    setValue (apvts, ParamIDs::depth, 0.0f);
    setValue (apvts, ParamIDs::mix, 100.0f);
    setAllSteps (apvts, false);

    waives::test::fillWithSine (buffer);
    reference.makeCopyOf (buffer);
    {
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);
    }

    waives::test::check (waives::test::buffersMatch (buffer, reference, 0.0f),
                         "depth 0 % leaves the signal bit-identical");

    //--------------------------------------------------------------------------
    // Every step open at full depth is still unity.
    processor.prepareToPlay (sampleRate, blockSize);
    setValue (apvts, ParamIDs::depth, 100.0f);
    setAllSteps (apvts, true);

    waives::test::fillWithSine (buffer);
    reference.makeCopyOf (buffer);
    {
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);
    }

    waives::test::check (waives::test::buffersMatch (buffer, reference, 0.0f),
                         "a fully open pattern is bit-identical at full depth");

    //--------------------------------------------------------------------------
    // Closed steps must actually close the gate.
    processor.prepareToPlay (sampleRate, blockSize);
    setValue (apvts, ParamIDs::shape, 1.0f);
    setAllSteps (apvts, false);

    runConstant (processor, buffer, 4800, 1.0f);
    const auto closedTail = runConstant (processor, buffer, 4800, 1.0f);

    waives::test::check (std::abs (closedTail) < 0.01f,
                         "closed steps settle the gate to silence");
    waives::test::check (processor.getCurrentGain() < 0.01f,
                         "the reported envelope follows the gate");

    //--------------------------------------------------------------------------
    // Mix 0 % and host bypass both return the untouched input.
    setValue (apvts, ParamIDs::mix, 0.0f);
    processor.prepareToPlay (sampleRate, blockSize);

    waives::test::fillWithSine (buffer);
    reference.makeCopyOf (buffer);
    {
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);
    }

    waives::test::check (waives::test::buffersMatch (buffer, reference, 1.0e-6f),
                         "mix 0 % is a dry pass-through");

    setValue (apvts, ParamIDs::mix, 100.0f);
    processor.prepareToPlay (sampleRate, blockSize);

    // The bypass crossfade takes 20 ms, so let it settle before comparing.
    {
        juce::MidiBuffer midi;

        for (int block = 0; block < 20; ++block)
        {
            waives::test::fillWithSine (buffer);
            processor.processBlockBypassed (buffer, midi);
        }
    }

    waives::test::fillWithSine (buffer);
    reference.makeCopyOf (buffer);
    {
        juce::MidiBuffer midi;
        processor.processBlockBypassed (buffer, midi);
    }

    waives::test::check (waives::test::buffersMatch (buffer, reference, 1.0e-6f),
                         "host bypass returns the dry signal");

    //--------------------------------------------------------------------------
    // The step index comes from the host timeline: a 1/16 step is 0.25 beats.
    processor.prepareToPlay (sampleRate, blockSize);
    setValue (apvts, ParamIDs::rate, 4.0f);    // 1/16
    setValue (apvts, ParamIDs::steps, 0.0f);   // four-step loop
    setValue (apvts, ParamIDs::depth, 100.0f);
    setValue (apvts, ParamIDs::shape, 1.0f);
    setValue (apvts, ParamIDs::mix, 100.0f);
    setAllSteps (apvts, false);
    setValue (apvts, ParamIDs::stepId (1).toRawUTF8(), 1.0f);

    playHead.hasPosition = true;
    playHead.isPlaying = true;
    playHead.bpm = 120.0;

    playHead.ppq = 0.25;                       // second sixteenth -> closed
    runConstant (processor, buffer, 2400, 1.0f);
    const auto onClosedStep = runConstant (processor, buffer, 2400, 1.0f);

    waives::test::check (std::abs (onClosedStep) < 0.01f,
                         "a closed step in the host timeline closes the gate");
    waives::test::check (processor.getCurrentStep() == 1,
                         "the closed sixteenth reports step 2");

    playHead.ppq = 1.0;                        // fifth sixteenth wraps to step 1
    runConstant (processor, buffer, 2400, 1.0f);
    const auto onOpenStep = runConstant (processor, buffer, 2400, 1.0f);

    waives::test::check (onOpenStep > 0.9f,
                         "the open step opens the gate again");
    waives::test::check (processor.getCurrentStep() == 0,
                         "the loop wraps back to the first step");

    //--------------------------------------------------------------------------
    // Without a host timeline the gate free-runs at the last known tempo.
    processor.prepareToPlay (sampleRate, blockSize);
    setValue (apvts, ParamIDs::steps, 0.0f);
    setAllSteps (apvts, false);
    // Step indices are zero-based internally: step 1 is the first step.
    // Open steps 2 and 4 so the free-run starts on a closed step.
    setValue (apvts, ParamIDs::stepId (2).toRawUTF8(), 1.0f);
    setValue (apvts, ParamIDs::stepId (4).toRawUTF8(), 1.0f);

    playHead.hasPosition = false;

    // 1/16 at 120 bpm is 0.125 s, i.e. 6000 samples at 48 kHz. Process a
    // little past the boundary so the last sample is well inside the next step.
    runConstant (processor, buffer, 6300, 1.0f);
    const auto freeRunClosed = runConstant (processor, buffer, 6300, 1.0f);

    waives::test::check (std::abs (freeRunClosed) < 0.01f,
                         "free-run advances to a closed step without a play head");

    const auto freeRunOpen = runConstant (processor, buffer, 6300, 1.0f);

    waives::test::check (freeRunOpen > 0.9f,
                         "free-run advances back to an open step");

    const auto freeRunClosedAgain = runConstant (processor, buffer, 6300, 1.0f);

    waives::test::check (std::abs (freeRunClosedAgain) < 0.01f,
                         "free-run keeps looping through the pattern");

    //--------------------------------------------------------------------------
    // Bus layout support.
    const auto monoLayout = waives::test::makeLayout (juce::AudioChannelSet::mono(),
                                                      juce::AudioChannelSet::mono());
    const auto stereoLayout = waives::test::makeLayout (juce::AudioChannelSet::stereo(),
                                                        juce::AudioChannelSet::stereo());

    waives::test::check (processor.isBusesLayoutSupported (monoLayout),
                         "mono in / mono out is supported");
    waives::test::check (processor.isBusesLayoutSupported (stereoLayout),
                         "stereo in / stereo out is supported");

    //--------------------------------------------------------------------------
    // Session state round-trips through the value tree.
    setValue (apvts, ParamIDs::rate, 2.0f);
    setValue (apvts, ParamIDs::depth, 37.0f);
    setValue (apvts, ParamIDs::stepId (5).toRawUTF8(), 0.0f);

    juce::MemoryBlock state;
    processor.getStateInformation (state);

    MyFirstTranceGateAudioProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());

    auto& restoredApvts = restored.getValueTreeState();
    const auto rateMatches  = std::abs (restoredApvts.getRawParameterValue (ParamIDs::rate)->load() - 2.0f) < 1.0e-4f;
    const auto depthMatches = std::abs (restoredApvts.getRawParameterValue (ParamIDs::depth)->load() - 37.0f) < 1.0e-4f;
    const auto stepMatches  = restoredApvts.getRawParameterValue (ParamIDs::stepId (5))->load() < 0.5f;

    waives::test::check (rateMatches && depthMatches && stepMatches,
                         "state round-trips rate, depth and pattern");

    return waives::test::report();
}
