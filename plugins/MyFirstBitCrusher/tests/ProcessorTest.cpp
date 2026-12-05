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

    void setParameterValue (MyFirstBitCrusherAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstBitCrusherAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstBitCrusherAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        buffer.applyGain (amplitude);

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

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    bool tailMatches (const juce::AudioBuffer<float>& a,
                      const juce::AudioBuffer<float>& b,
                      float tolerance = 1.0e-6f)
    {
        const auto start = a.getNumSamples() / 2;
        const auto length = a.getNumSamples() - start;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            for (int i = start; i < start + length; ++i)
            {
                if (! std::isfinite (a.getSample (channel, i)))
                    return false;

                if (std::abs (a.getSample (channel, i) - b.getSample (channel, i)) > tolerance)
                    return false;
            }
        }

        return true;
    }

    void setNeutralWet (MyFirstBitCrusherAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % returns the dry signal bit-for-bit, whatever the crusher is doing.
    {
        MyFirstBitCrusherAudioProcessor processor;

        setParameterValue (processor, ParamIDs::bits, 2.0f);
        setParameterValue (processor, ParamIDs::downsample, 8.0f);
        setParameterValue (processor, ParamIDs::drive, 12.0f);
        setParameterValue (processor, ParamIDs::tone, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter is a separate path from the host bypass.
    {
        MyFirstBitCrusherAudioProcessor processor;

        setParameterValue (processor, ParamIDs::bits, 2.0f);
        setParameterValue (processor, ParamIDs::downsample, 8.0f);
        setParameterValue (processor, ParamIDs::drive, 12.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 2.0f);
        setParameterValue (processor, ParamIDs::downsample, 8.0f);
        setParameterValue (processor, ParamIDs::drive, 12.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (tailMatches (buffer, reference), "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // A 2-bit quantiser has 0.5 steps, so every wet sample must land on a level.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 2.0f);
        setParameterValue (processor, ParamIDs::downsample, 1.0f);
        setNeutralWet (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto step = 0.5f;
        bool onLevel = true;
        int distinctLevels = 0;
        float lastLevel = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = buffer.getSample (0, i);
            const auto level = std::round (value / step);

            if (std::abs (value - level * step) > 1.0e-5f)
                onLevel = false;

            if (i == 0 || std::abs (level * step - lastLevel) > 1.0e-5f)
            {
                ++distinctLevels;
                lastLevel = level * step;
            }
        }

        check (onLevel, "2-bit output lands on 0.5-spaced quantisation levels");
        check (distinctLevels >= 3, "the 2-bit quantiser produces several levels");
        check (! buffersMatch (buffer, reference, 0.01f),
               "the crusher audibly changes a full-scale sine");
    }

    //==========================================================================
    // 16 bits is the cleanest setting; the error must stay below half a step.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 16.0f);
        setParameterValue (processor, ParamIDs::downsample, 1.0f);
        setNeutralWet (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        float maximumError = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumError = juce::jmax (maximumError,
                                       std::abs (buffer.getSample (0, i) - reference.getSample (0, i)));

        check (maximumError < 2.0e-5f, "16-bit quantisation stays within half a step of the input");
    }

    //==========================================================================
    // Sample-and-hold: with a factor of 8 the output changes about once per 8
    // samples, while the original changes every sample.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 16.0f);
        setParameterValue (processor, ParamIDs::downsample, 8.0f);
        setNeutralWet (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;
        processAll (processor, buffer);

        // The warmup is a whole number of hold groups, so group boundaries sit
        // on multiples of eight. Two held samples can be equal when they
        // straddle a sine peak, so the hold is checked directly.
        bool holdsEight = true;
        int groupChanges = 0;

        for (int i = 0; i + 1 < buffer.getNumSamples(); ++i)
        {
            const auto difference = std::abs (buffer.getSample (0, i + 1) - buffer.getSample (0, i));

            if (i % 8 != 7 && difference > 1.0e-7f)
                holdsEight = false;

            if (i % 8 == 7 && difference > 1.0e-7f)
                ++groupChanges;
        }

        check (holdsEight, "downsample 8x holds each sample for eight samples");
        check (groupChanges > buffer.getNumSamples() / 8 - 200,
               "the held value still follows the input at the group boundaries");
        check (! buffersMatch (buffer, reference, 0.01f),
               "downsampling aliases a 440 Hz sine");
    }

    //==========================================================================
    // Drive is gain into the quantiser; 6 dB must double the level.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 16.0f);
        setParameterValue (processor, ParamIDs::downsample, 1.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 6.0f);

        auto warmup = makeSine (440.0, 0.2, 0.1f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 0.1f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of drive doubles the output level");
    }

    //==========================================================================
    // Output trim happens after the crusher.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 16.0f);
        setParameterValue (processor, ParamIDs::downsample, 1.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb + 6.0) < 0.1, "-6 dB of output trim halves the output level");
    }

    //==========================================================================
    // Mix is a sample-aligned crossfade. A DC input of 0.3 at 2 bits quantises
    // to 0.5, so 50 % mix has to settle at 0.4.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 2.0f);
        setParameterValue (processor, ParamIDs::downsample, 1.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 50.0f);

        juce::AudioBuffer<float> warmup (2, (int) (sampleRate * 0.2));

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < warmup.getNumSamples(); ++i)
                warmup.setSample (channel, i, 0.3f);

        processAll (processor, warmup);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.1));

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, 0.3f);

        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, buffer.getNumSamples() - 1) - 0.4f) < 1.0e-4f,
               "50 % mix blends 0.3 dry with 0.5 quantised to 0.4");
    }

    //==========================================================================
    // Tone is a low-pass after the quantiser: fully left it darkens a 5 kHz
    // sine, fully right it is open.
    {
        MyFirstBitCrusherAudioProcessor dark;
        prepare (dark);

        setParameterValue (dark, ParamIDs::bits, 16.0f);
        setParameterValue (dark, ParamIDs::downsample, 1.0f);
        setParameterValue (dark, ParamIDs::drive, 0.0f);
        setParameterValue (dark, ParamIDs::output, 0.0f);
        setParameterValue (dark, ParamIDs::mix, 100.0f);
        setParameterValue (dark, ParamIDs::tone, 0.0f);

        auto warmup = makeSine (5000.0, 0.2);
        processAll (dark, warmup);

        auto darkBuffer = makeSine (5000.0, 0.5);
        const auto reference = darkBuffer;
        processAll (dark, darkBuffer);

        const auto attenuation = tailRmsDb (darkBuffer, 0) - tailRmsDb (reference, 0);
        check (attenuation < -20.0, "tone 0 % attenuates a 5 kHz sine");

        MyFirstBitCrusherAudioProcessor open;
        prepare (open);

        setParameterValue (open, ParamIDs::bits, 16.0f);
        setParameterValue (open, ParamIDs::downsample, 1.0f);
        setParameterValue (open, ParamIDs::drive, 0.0f);
        setParameterValue (open, ParamIDs::output, 0.0f);
        setParameterValue (open, ParamIDs::mix, 100.0f);
        setParameterValue (open, ParamIDs::tone, 100.0f);

        auto openWarmup = makeSine (5000.0, 0.2);
        processAll (open, openWarmup);

        auto openBuffer = makeSine (5000.0, 0.5);
        processAll (open, openBuffer);

        const auto openAttenuation = tailRmsDb (openBuffer, 0) - tailRmsDb (reference, 0);
        check (std::abs (openAttenuation) < 0.1, "tone 100 % leaves the 5 kHz sine open");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstBitCrusherAudioProcessor processor;

        for (const auto* id : { ParamIDs::bits, ParamIDs::downsample, ParamIDs::drive,
                                ParamIDs::tone, ParamIDs::output, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto normalised : { 0.0f, 0.3333f, 0.5f, 0.7777f, 1.0f })
            {
                const auto first = parameter->getText (normalised, 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed, even with a heavy
    // setting: the first block must not ramp down from the wet signal.
    {
        MyFirstBitCrusherAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bits, 1.0f);
        setParameterValue (processor, ParamIDs::downsample, 64.0f);
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstBitCrusherAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bits, 5.0f);
        setParameterValue (processor, ParamIDs::downsample, 7.0f);
        setParameterValue (processor, ParamIDs::tone, 33.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstBitCrusherAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* bits = restored.getValueTreeState().getParameter (ParamIDs::bits);
        auto* downsample = restored.getValueTreeState().getParameter (ParamIDs::downsample);

        check (std::abs (bits->convertFrom0to1 (bits->getValue()) - 5.0f) < 0.1f,
               "the bit depth survives a state round-trip");
        check (std::abs (downsample->convertFrom0to1 (downsample->getValue()) - 7.0f) < 0.1f,
               "the downsampling factor survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstBitCrusherAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstBitCrusherAudioProcessorEditor> editor (
            static_cast<MyFirstBitCrusherAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 400);

            auto* bitsSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("bitsSlider"));
            auto* downsampleSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("downsampleSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (bitsSlider != nullptr && downsampleSlider != nullptr && mixSlider != nullptr,
                   "the bits, downsample and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 400,
                   "640x400 is the smallest size the layout allows");

            if (bitsSlider != nullptr && downsampleSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::bits, 5.0f);
                setParameterValue (editorProcessor, ParamIDs::downsample, 9.0f);

                check (std::abs (bitsSlider->getValue() - 5.0) < 0.01,
                       "the bit depth parameter reaches its knob");
                check (std::abs (downsampleSlider->getValue() - 9.0) < 0.01,
                       "the downsampling parameter reaches its knob");

                check (! bitsSlider->getBounds().intersects (downsampleSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
