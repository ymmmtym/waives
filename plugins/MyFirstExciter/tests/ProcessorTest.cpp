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

    void setParameterValue (MyFirstExciterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstExciterAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstExciterAudioProcessor& processor,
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

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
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

    /** Magnitude of one bin, measured over the second half of the buffer. */
    double toneLevelDb (const juce::AudioBuffer<float>& buffer, int channel, double frequency)
    {
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0, imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            real += value * std::cos (increment * i);
            imaginary -= value * std::sin (increment * i);
        }

        const auto magnitude = 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
        return juce::Decibels::gainToDecibels (magnitude, -120.0);
    }

    void setDefaults (MyFirstExciterAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::frequency, 5000.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // Mix at 0 % is the dry signal, so the exciter can be blended in parallel.
    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // With no drive the split must not change the level of the top band.
    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto difference = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));

        const auto message = "0 dB drive leaves the top band at its original level ("
                             + juce::String (difference, 3) + " dB)";
        check (difference < 0.5, message.toRawUTF8());
    }

    //==========================================================================
    // Drive has to generate harmonics: the third harmonic of an 8 kHz tone
    // must rise well above what the undriven path produces.
    {
        MyFirstExciterAudioProcessor clean;
        MyFirstExciterAudioProcessor driven;

        setDefaults (clean);
        setDefaults (driven);
        setParameterValue (driven, ParamIDs::drive, 18.0f);
        prepare (clean);
        prepare (driven);

        auto cleanBuffer = makeSine (8000.0, 0.5);
        auto drivenBuffer = cleanBuffer;

        processAll (clean, cleanBuffer);
        processAll (driven, drivenBuffer);

        const auto cleanRatio = toneLevelDb (cleanBuffer, 0, 24000.0)
                                    - toneLevelDb (cleanBuffer, 0, 8000.0);
        const auto drivenRatio = toneLevelDb (drivenBuffer, 0, 24000.0)
                                    - toneLevelDb (drivenBuffer, 0, 8000.0);

        check (drivenRatio > cleanRatio + 10.0,
               "18 dB of drive adds a third harmonic that the clean path does not have");
    }

    //==========================================================================
    // The low band is never saturated, so a bass note keeps its level even at
    // full drive.
    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        prepare (processor);
        setParameterValue (processor, ParamIDs::drive, 18.0f);

        auto buffer = makeSine (200.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto difference = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));

        check (difference < 0.1, "a 200 Hz tone is untouched by 18 dB of drive");
    }

    //==========================================================================
    // Output trim.
    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        prepare (processor);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        auto buffer = makeSine (200.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of output trim doubles the level");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstExciterAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        prepare (processor);

        auto warmup = makeSine (8000.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (8000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstExciterAudioProcessor processor;

        auto checkTextSettles = [&processor] (const char* id, std::initializer_list<float> values)
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        };

        checkTextSettles (ParamIDs::frequency, { 2000.0f, 5000.0f, 9999.6f, 12000.0f });
        checkTextSettles (ParamIDs::drive, { 0.0f, 12.0f, 24.0f });
        checkTextSettles (ParamIDs::output, { -12.0f, 0.0f, 12.0f });
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstExciterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 7200.0f);
        setParameterValue (processor, ParamIDs::drive, 9.5f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstExciterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::frequency);
        auto* drive = restored.getValueTreeState().getParameter (ParamIDs::drive);

        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 7200.0f) < 0.5f,
               "the split frequency survives a state round-trip");
        check (std::abs (drive->convertFrom0to1 (drive->getValue()) - 9.5f) < 0.1f,
               "the drive survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstExciterAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstExciterAudioProcessorEditor> editor (
            static_cast<MyFirstExciterAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 440);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* driveSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("driveSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (frequencySlider != nullptr && driveSlider != nullptr && mixSlider != nullptr,
                   "the split, drive and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 440,
                   "700x440 is the smallest size the layout allows");

            if (frequencySlider != nullptr && driveSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 6500.0f);
                setParameterValue (editorProcessor, ParamIDs::drive, 11.5f);

                check (std::abs (frequencySlider->getValue() - 6500.0) < 0.01,
                       "the split frequency parameter reaches its knob");
                check (std::abs (driveSlider->getValue() - 11.5) < 0.01,
                       "the drive parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (driveSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
