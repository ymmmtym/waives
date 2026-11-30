// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstdio>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    void setParameterValue (MyFirstTransientShaperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void processAll (MyFirstTransientShaperAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int chunkSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    // A drum-like hit: a sine with an exponential decay, so the signal has both
    // a leading edge and a tail to shape.
    juce::AudioBuffer<float> makeDecayingHit (double rate, double frequency,
                                              double decaySeconds, int numChannels = 2)
    {
        const auto numSamples = (int) (rate * 1.0);
        juce::AudioBuffer<float> buffer (numChannels, numSamples);

        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / rate;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto time = (double) i / rate;
                samples[i] = (float) (0.5 * std::exp (-time / decaySeconds) * std::sin (increment * i));
            }
        }

        return buffer;
    }

    float peakInWindow (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        return buffer.getMagnitude (0, juce::jmax (0, start), juce::jmax (0, length));
    }

    double rmsInWindow (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;
        const auto* samples = buffer.getReadPointer (0);

        for (int i = start; i < start + length; ++i)
            sum += (double) samples[i] * (double) samples[i];

        return std::sqrt (sum / (double) juce::jmax (1, length));
    }

    void prepare (MyFirstTransientShaperAudioProcessor& processor,
                  double rate = sampleRate,
                  int samplesPerBlock = blockSize)
    {
        processor.setPlayConfigDetails (2, 2, rate, samplesPerBlock);
        processor.prepareToPlay (rate, samplesPerBlock);
    }
}

//==============================================================================
int main()
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;

    MyFirstTransientShaperAudioProcessor processor;

    check (processor.getName() == "MyFirstTransientShaper", "the plugin reports its name");
    check (! processor.acceptsMidi() && ! processor.producesMidi(), "it is not a MIDI effect");
    check (std::abs (processor.getTailLengthSeconds()) < 1.0e-9, "it adds no tail");

    //==========================================================================
    // Bus layouts: mono and stereo, matching in and out.
    {
        const auto mono = makeLayout (juce::AudioChannelSet::mono(),
                                      juce::AudioChannelSet::mono());
        const auto stereo = makeLayout (juce::AudioChannelSet::stereo(),
                                        juce::AudioChannelSet::stereo());
        const auto mismatched = makeLayout (juce::AudioChannelSet::mono(),
                                            juce::AudioChannelSet::stereo());

        check (processor.isBusesLayoutSupported (mono), "mono in / mono out is supported");
        check (processor.isBusesLayoutSupported (stereo), "stereo in / stereo out is supported");
        check (! processor.isBusesLayoutSupported (mismatched),
               "a mismatched layout is rejected");
    }

    //==========================================================================
    // Both knobs at 0 are a bit-exact pass-through.
    {
        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeDecayingHit (sampleRate, 200.0, 0.15);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer, blockSize);

        check (buffersMatch (buffer, reference, 0.0f),
               "attack and sustain at 0 are a bit-exact pass-through");
    }

    //==========================================================================
    // Attack lifts the leading edge; sustain shortens the tail.
    {
        const auto onsetWindow = (int) (sampleRate * 0.03);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        prepare (processor);

        auto neutral = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, neutral, blockSize);
        const auto neutralPeak = peakInWindow (neutral, 0, onsetWindow);

        setParameterValue (processor, ParamIDs::attack, 100.0f);
        prepare (processor);

        auto attacked = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, attacked, blockSize);
        const auto attackedPeak = peakInWindow (attacked, 0, onsetWindow);

        check (attackedPeak > neutralPeak * 1.1f,
               "attack at +100 % lifts the leading edge");

        // The tail is measured well after the onset, where the fast envelope
        // has fallen below the slow one.
        const auto tailStart = (int) (sampleRate * 0.2);
        const auto tailLength = (int) (sampleRate * 0.2);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        prepare (processor);

        auto neutralTail = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, neutralTail, blockSize);
        const auto neutralRms = rmsInWindow (neutralTail, tailStart, tailLength);

        setParameterValue (processor, ParamIDs::sustain, -100.0f);
        prepare (processor);

        auto gated = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, gated, blockSize);
        const auto gatedRms = rmsInWindow (gated, tailStart, tailLength);

        check (gatedRms < neutralRms * 0.6,
               "sustain at -100 % shortens the tail");

        setParameterValue (processor, ParamIDs::sustain, 100.0f);
        prepare (processor);

        auto lifted = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, lifted, blockSize);
        const auto liftedRms = rmsInWindow (lifted, tailStart, tailLength);

        check (liftedRms > neutralRms * 1.05,
               "sustain at +100 % lifts the body");
    }

    //==========================================================================
    // Mix blends with the untouched input; bypass restores it exactly.
    {
        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::sustain, -100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto dryMix = makeDecayingHit (sampleRate, 200.0, 0.15);
        juce::AudioBuffer<float> reference (dryMix);
        processAll (processor, dryMix, blockSize);

        check (buffersMatch (dryMix, reference, 0.0f),
               "mix at 0 % is a bit-exact pass-through");

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto bypassed = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, bypassed, blockSize);

        check (buffersMatch (bypassed, reference, 0.0f),
               "the bypass parameter is a bit-exact pass-through");

        // The host path goes through processBlockBypassed(); the wet amount
        // fades over 20 ms, so the settled part of the block is the dry input.
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto hostBypassed = makeDecayingHit (sampleRate, 200.0, 0.15);
        juce::MidiBuffer midi;

        for (int start = 0; start < hostBypassed.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, hostBypassed.getNumSamples() - start);
            juce::AudioBuffer<float> view (hostBypassed.getArrayOfWritePointers(),
                                           hostBypassed.getNumChannels(), start, length);
            processor.processBlockBypassed (view, midi);
        }

        const auto settled = (int) (sampleRate * 0.1);
        bool settledIsDry = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = settled; i < hostBypassed.getNumSamples(); ++i)
                if (std::abs (hostBypassed.getSample (channel, i)
                              - reference.getSample (channel, i)) > 1.0e-6f)
                    settledIsDry = false;

        check (settledIsDry, "processBlockBypassed() settles on the dry input");
    }

    //==========================================================================
    // A knob move reaches the sound without a fresh prepareToPlay().
    {
        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        prepare (processor);

        auto neutral = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, neutral, blockSize);
        const auto neutralPeak = peakInWindow (neutral, 0, (int) (sampleRate * 0.03));

        // Same instance, no fresh prepare: this is what turning a knob does.
        setParameterValue (processor, ParamIDs::attack, 100.0f);

        auto turned = makeDecayingHit (sampleRate, 200.0, 0.15);
        processAll (processor, turned, blockSize);
        const auto turnedPeak = peakInWindow (turned, 0, (int) (sampleRate * 0.03));

        check (turnedPeak > neutralPeak * 1.05f,
               "an attack move reaches the sound without a fresh prepare");

        prepare (processor);
    }

    //==========================================================================
    // Extreme settings must stay finite and bounded at every sample rate.
    {
        for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            setParameterValue (processor, ParamIDs::attack, 100.0f);
            setParameterValue (processor, ParamIDs::sustain, 100.0f);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::output, 12.0f);

            prepare (processor, rate);

            auto hot = makeDecayingHit (rate, 200.0, 0.15);
            hot.applyGain (1.9f);   // drive the input close to full scale
            processAll (processor, hot, blockSize);

            bool finite = true;
            float peak = 0.0f;

            for (int channel = 0; channel < hot.getNumChannels(); ++channel)
                for (int i = 0; i < hot.getNumSamples(); ++i)
                {
                    const auto value = hot.getSample (channel, i);
                    finite = finite && std::isfinite (value);
                    peak = juce::jmax (peak, std::abs (value));
                }

            const auto label = juce::String ("extremes stay finite at ")
                             + juce::String (rate / 1000.0, 1) + " kHz";

            check (finite, label.toRawUTF8());
            check (peak < 16.0f, "the gain ceiling keeps the output bounded");
        }
    }

    //==========================================================================
    // State round-trip through the host's save/load hooks.
    {
        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        setParameterValue (processor, ParamIDs::attack, 42.5f);
        setParameterValue (processor, ParamIDs::sustain, -37.0f);
        setParameterValue (processor, ParamIDs::output, 3.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        check (state.getSize() > 0, "getStateInformation() produces data");

        MyFirstTransientShaperAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredState = restored.getValueTreeState();

        check (std::abs (restoredState.getRawParameterValue (ParamIDs::attack)->load() - 42.5f) < 1.0e-3f,
               "state restores the attack");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::sustain)->load() + 37.0f) < 1.0e-3f,
               "state restores the sustain");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::output)->load() - 3.5f) < 1.0e-3f,
               "state restores the output");

        const char garbage[] = "this is not a plugin state";
        restored.setStateInformation (garbage, (int) sizeof (garbage));
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::attack)->load() - 42.5f) < 1.0e-3f,
               "garbage state is ignored");
    }

    //==========================================================================
    // Factory presets.
    {
        check (processor.getNumPrograms() >= 3, "factory presets are published");

        bool namesAreFilled = true;

        for (int program = 0; program < processor.getNumPrograms(); ++program)
            namesAreFilled = namesAreFilled && processor.getProgramName (program).isNotEmpty();

        check (namesAreFilled, "every preset has a name");
        check (processor.getProgramName (processor.getNumPrograms()).isEmpty(),
               "an out-of-range preset name is empty");

        processor.setCurrentProgram (1);
        check (processor.getCurrentProgram() == 1, "setCurrentProgram() selects the program");

        auto& apvts = processor.getValueTreeState();
        const auto attackAtPresetOne = apvts.getRawParameterValue (ParamIDs::attack)->load();

        processor.setCurrentProgram (2);
        check (std::abs (apvts.getRawParameterValue (ParamIDs::attack)->load() - attackAtPresetOne) > 0.1f,
               "presets change the parameters");

        processor.setCurrentProgram (processor.getNumPrograms());
        check (processor.getCurrentProgram() == 2, "an out-of-range program is ignored");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide at the smallest allowed size.
    {
        MyFirstTransientShaperAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstTransientShaperAudioProcessorEditor> editor (
            static_cast<MyFirstTransientShaperAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (480, 360);

            auto* attackSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("attackSlider"));
            auto* sustainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sustainSlider"));

            check (attackSlider != nullptr && sustainSlider != nullptr,
                   "the attack and sustain knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 480
                       && constrainer->getMinimumHeight() == 360,
                   "480x360 is the smallest size the layout allows");

            if (attackSlider != nullptr && sustainSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::attack, 65.0f);
                setParameterValue (editorProcessor, ParamIDs::sustain, -45.0f);

                check (std::abs (attackSlider->getValue() - 65.0) < 0.01,
                       "the attack parameter reaches its knob");
                check (std::abs (sustainSlider->getValue() + 45.0) < 0.01,
                       "the sustain parameter reaches its knob");

                check (! attackSlider->getBounds().intersects (sustainSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");

                editor->setSize (900, 620);
                check (sustainSlider->getBounds().getHeight() > 0,
                       "the layout survives the largest size");
            }

            editor.reset();
            editorProcessor.releaseResources();
        }
    }

    processor.releaseResources();

    return waives::test::report();
}
