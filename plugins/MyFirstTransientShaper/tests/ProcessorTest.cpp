// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    int samples (double seconds) { return (int) (seconds * sampleRate); }

    void setParameterValue (MyFirstTransientShaperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTransientShaperAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTransientShaperAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    /** Lets the parameter smoothers reach their targets before a measurement,
        without moving the detectors away from silence. */
    void settle (MyFirstTransientShaperAudioProcessor& processor)
    {
        juce::AudioBuffer<float> silence (2, samples (0.25));
        silence.clear();
        processAll (processor, silence);
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, samples (seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);

        return buffer;
    }

    /** Silence, then a burst of `length` seconds starting at `start`. */
    juce::AudioBuffer<float> makeBurst (double frequency, double totalSeconds,
                                        double start, double length, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, samples (totalSeconds));
        buffer.clear();

        const auto first = samples (start);
        const auto count = samples (length);

        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < count && first + i < buffer.getNumSamples(); ++i)
                data[first + i] = (float) (amplitude * std::sin (increment * i));
        }

        return buffer;
    }

    /** Exponentially decaying sine, the shape of a plucked string. */
    juce::AudioBuffer<float> makeDecayingSine (double frequency, double seconds,
                                               double decaySeconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, samples (seconds));
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto t = (double) i / sampleRate;
                data[i] = (float) (amplitude * std::exp (-t / decaySeconds) * std::sin (increment * i));
            }
        }

        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    double windowRmsDb (const juce::AudioBuffer<float>& buffer, int channel,
                        double startSeconds, double lengthSeconds)
    {
        return rmsDb (buffer, channel, samples (startSeconds), samples (lengthSeconds));
    }

    /** Onset level minus the level of the burst's steady part. A shaper with
        attack boost raises this, a shaper with attack cut lowers it. */
    double onsetContrastDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        return windowRmsDb (buffer, channel, 0.1, 0.008)
               - windowRmsDb (buffer, channel, 0.25, 0.04);
    }
}

int main()
{
    //==========================================================================
    // Attack 0 % / sustain 0 % is mathematically transparent: the shaping
    // exponent is exactly zero, so the gain stays at 1.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto buffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "attack 0 % and sustain 0 % pass the signal through unchanged");
    }

    //==========================================================================
    // Attack boost lifts the onset relative to the body of the burst.
    {
        MyFirstTransientShaperAudioProcessor neutral;
        MyFirstTransientShaperAudioProcessor boosted;
        MyFirstTransientShaperAudioProcessor cut;

        for (auto* processor : { &neutral, &boosted, &cut })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::sustain, 0.0f);
            setParameterValue (*processor, ParamIDs::output, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::bypass, 0.0f);
            setParameterValue (*processor, ParamIDs::speed, 2.0f);
        }

        setParameterValue (neutral, ParamIDs::attack, 0.0f);
        setParameterValue (boosted, ParamIDs::attack, 100.0f);
        setParameterValue (cut, ParamIDs::attack, -100.0f);

        settle (neutral);
        settle (boosted);
        settle (cut);

        auto neutralBuffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        auto boostedBuffer = neutralBuffer;
        auto cutBuffer = neutralBuffer;

        processAll (neutral, neutralBuffer);
        processAll (boosted, boostedBuffer);
        processAll (cut, cutBuffer);

        const auto neutralContrast = onsetContrastDb (neutralBuffer, 0);
        const auto boostedContrast = onsetContrastDb (boostedBuffer, 0);
        const auto cutContrast = onsetContrastDb (cutBuffer, 0);

        check (boostedContrast > neutralContrast + 2.0,
               "attack +100 % lifts the onset by more than 2 dB");
        check (cutContrast < neutralContrast - 2.0,
               "attack -100 % pushes the onset down by more than 2 dB");
        check (cutContrast < boostedContrast - 4.0,
               "attack boost and attack cut move the onset in opposite directions");
    }

    //==========================================================================
    // Sustain boost lifts the tail of a decaying note, sustain cut lowers it.
    {
        MyFirstTransientShaperAudioProcessor neutral;
        MyFirstTransientShaperAudioProcessor boosted;
        MyFirstTransientShaperAudioProcessor cut;

        for (auto* processor : { &neutral, &boosted, &cut })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::attack, 0.0f);
            setParameterValue (*processor, ParamIDs::output, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::bypass, 0.0f);
            setParameterValue (*processor, ParamIDs::speed, 2.0f);
        }

        setParameterValue (neutral, ParamIDs::sustain, 0.0f);
        setParameterValue (boosted, ParamIDs::sustain, 100.0f);
        setParameterValue (cut, ParamIDs::sustain, -100.0f);

        settle (neutral);
        settle (boosted);
        settle (cut);

        auto neutralBuffer = makeDecayingSine (220.0, 0.6, 0.1, 0.6);
        auto boostedBuffer = neutralBuffer;
        auto cutBuffer = neutralBuffer;

        processAll (neutral, neutralBuffer);
        processAll (boosted, boostedBuffer);
        processAll (cut, cutBuffer);

        const auto neutralTail = windowRmsDb (neutralBuffer, 0, 0.15, 0.15);
        const auto boostedTail = windowRmsDb (boostedBuffer, 0, 0.15, 0.15);
        const auto cutTail = windowRmsDb (cutBuffer, 0, 0.15, 0.15);

        check (boostedTail > neutralTail + 1.0, "sustain +100 % lifts the decaying tail by more than 1 dB");
        check (cutTail < neutralTail - 1.0, "sustain -100 % lowers the decaying tail by more than 1 dB");
    }

    //==========================================================================
    // Output trim is applied after shaping, so 6 dB doubles a steady signal
    // that the shaper leaves alone.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = windowRmsDb (buffer, 0, 0.3, 0.15) - windowRmsDb (reference, 0, 0.3, 0.15);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of output trim doubles the level");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal even while the shaper is working hard.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::sustain, -50.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        settle (processor);

        auto buffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        settle (processor);

        auto buffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        settle (processor);

        auto buffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare a window well after it.
        const auto difference = std::abs (windowRmsDb (buffer, 0, 0.3, 0.05)
                                          - windowRmsDb (reference, 0, 0.3, 0.05));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // The shaping meter holds the peak until it is read, then resets.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        processAll (processor, buffer);

        const auto peak = processor.getPeakShapingDb();

        check (peak > 3.0f, "the meter reports the shaping gain");
        check (std::abs (processor.getPeakShapingDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // A faster detector reacts to a shorter transient, so the same burst is
    // shaped differently: that is what the speed control is for.
    {
        MyFirstTransientShaperAudioProcessor fast;
        MyFirstTransientShaperAudioProcessor slow;

        for (auto* processor : { &fast, &slow })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::attack, 100.0f);
            setParameterValue (*processor, ParamIDs::sustain, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            settle (*processor);
        }

        setParameterValue (fast, ParamIDs::speed, 0.5f);
        setParameterValue (slow, ParamIDs::speed, 20.0f);

        auto fastBuffer = makeBurst (220.0, 0.6, 0.1, 0.3, 0.5);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (onsetContrastDb (fastBuffer, 0) > onsetContrastDb (slowBuffer, 0) + 1.0,
               "a faster detector lifts a short onset further than a slow one");
    }

    //==========================================================================
    // Mono and stereo are supported, mono-in / stereo-out is not.
    {
        MyFirstTransientShaperAudioProcessor processor;

        check (processor.checkBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.checkBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.checkBusesLayoutSupported (
                    makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo())),
               "mono in / stereo out is rejected");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstTransientShaperAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::sustain, ParamIDs::speed,
                                ParamIDs::output, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { -100.0f, -12.5f, 0.0f, 2.0f, 19.96f, 20.0f, 100.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed: the first block must
    // not ramp down from the shaped signal.
    {
        MyFirstTransientShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeBurst (220.0, 0.3, 0.05, 0.1, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 42.0f);
        setParameterValue (processor, ParamIDs::sustain, -17.0f);
        setParameterValue (processor, ParamIDs::output, -3.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTransientShaperAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* attack = restored.getValueTreeState().getParameter (ParamIDs::attack);
        auto* sustain = restored.getValueTreeState().getParameter (ParamIDs::sustain);
        auto* output = restored.getValueTreeState().getParameter (ParamIDs::output);

        check (std::abs (attack->convertFrom0to1 (attack->getValue()) - 42.0f) < 0.1f,
               "the attack survives a state round-trip");
        check (std::abs (sustain->convertFrom0to1 (sustain->getValue()) + 17.0f) < 0.1f,
               "the sustain survives a state round-trip");
        check (std::abs (output->convertFrom0to1 (output->getValue()) + 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstTransientShaperAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstTransientShaperAudioProcessorEditor> editor (
            static_cast<MyFirstTransientShaperAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 400);

            auto* attackSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("attackSlider"));
            auto* sustainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sustainSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (attackSlider != nullptr && sustainSlider != nullptr && mixSlider != nullptr,
                   "the attack, sustain and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 400,
                   "640x400 is the smallest size the layout allows");

            if (attackSlider != nullptr && sustainSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::attack, 37.5f);
                setParameterValue (editorProcessor, ParamIDs::sustain, -22.5f);

                check (std::abs (attackSlider->getValue() - 37.5) < 0.01,
                       "the attack parameter reaches its knob");
                check (std::abs (sustainSlider->getValue() + 22.5) < 0.01,
                       "the sustain parameter reaches its knob");

                check (! attackSlider->getBounds().intersects (sustainSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
