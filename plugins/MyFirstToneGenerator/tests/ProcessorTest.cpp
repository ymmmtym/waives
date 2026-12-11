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

    void setParameterValue (MyFirstToneGeneratorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstToneGeneratorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstToneGeneratorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSilence (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    double tailRms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rms (buffer, channel, start, buffer.getNumSamples() - start);
    }

    float peak (const juce::AudioBuffer<float>& buffer, int channel)
    {
        float maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum, std::abs (buffer.getSample (channel, i)));

        return maximum;
    }

    double measureFrequency (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 4;
        const auto length = buffer.getNumSamples() / 2;
        int crossings = 0;
        float previous = buffer.getSample (channel, start);

        for (int i = 1; i < length; ++i)
        {
            const auto current = buffer.getSample (channel, start + i);

            if (previous <= 0.0f && current > 0.0f)
                ++crossings;

            previous = current;
        }

        return (double) crossings * sampleRate / (double) length;
    }

    // Energy below and above roughly 200 Hz from a one-pole split. Pink noise
    // must put far more energy in the low band than white noise does.
    double lowHighRatio (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto coefficient = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                                     * 200.0 / sampleRate);
        double low = 0.0;
        double lowSum = 0.0;
        double highSum = 0.0;
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            low += coefficient * (value - low);

            lowSum += low * low;
            const auto high = value - low;
            highSum += high * high;
        }

        return std::sqrt (lowSum / juce::jmax (1.0e-12, highSum));
    }

    void setDefaults (MyFirstToneGeneratorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::waveform, 0.0f);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::level, -18.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // The default setting generates a -18 dBFS, 1 kHz sine in both channels.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        auto buffer = makeSilence (1.0);
        processAll (processor, buffer);

        const auto expectedRms = 0.12589254117941673 / std::sqrt (2.0);

        check (std::abs (tailRms (buffer, 0) - expectedRms) < 0.005,
               "the default -18 dBFS sine has the expected RMS level");
        check (std::abs (tailRms (buffer, 1) - expectedRms) < 0.005,
               "the sine is present in both channels");
        check (std::abs (measureFrequency (buffer, 0) - 1000.0) < 5.0,
               "the default sine runs at 1 kHz");
    }

    //==========================================================================
    // The level parameter scales the generator and the frequency parameter
    // moves it.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::level, -6.0f);
        setParameterValue (processor, ParamIDs::frequency, 440.0f);

        auto buffer = makeSilence (1.0);
        processAll (processor, buffer);

        check (std::abs (peak (buffer, 0) - 0.5011872336272722f) < 0.005f,
               "-6 dBFS gives a sine peak of 0.5");
        check (std::abs (measureFrequency (buffer, 0) - 440.0) < 5.0,
               "the frequency parameter reaches the oscillator");
    }

    //==========================================================================
    // Mix at 0 % is a true pass-through even while the generator runs.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 % mix passes the input through unchanged");
    }

    //==========================================================================
    // White noise is broadband and decorrelated between channels.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::waveform, 1.0f);
        setParameterValue (processor, ParamIDs::level, -6.0f);

        auto buffer = makeSilence (1.0);
        processAll (processor, buffer);

        double difference = 0.0;
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        for (int i = 0; i < length; ++i)
        {
            const auto delta = (double) buffer.getSample (0, start + i)
                                   - (double) buffer.getSample (1, start + i);
            difference += delta * delta;
        }

        difference = std::sqrt (difference / (double) length);

        check (tailRms (buffer, 0) > 0.1 && tailRms (buffer, 0) < 0.7,
               "white noise has a sensible level");
        check (difference > 0.2, "white noise is decorrelated between channels");
    }

    //==========================================================================
    // Pink noise must tilt towards the low end compared with white noise.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::waveform, 1.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);

        auto white = makeSilence (2.0);
        processAll (processor, white);
        const auto whiteRatio = lowHighRatio (white, 0);

        setParameterValue (processor, ParamIDs::waveform, 2.0f);

        auto pink = makeSilence (2.0);
        processAll (processor, pink);
        const auto pinkRatio = lowHighRatio (pink, 0);

        check (pinkRatio > 2.5 * whiteRatio, "pink noise carries more low-end energy than white noise");
        check (tailRms (pink, 0) > 0.02, "pink noise is not silent");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSilence (0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::level, 0.0f);

        auto warmup = makeSilence (0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (rms (buffer, 0, start, length) - rms (reference, 0, start, length)) < 0.001,
               "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstToneGeneratorAudioProcessor processor;

        struct TextCase { const char* id; std::initializer_list<float> values; };

        const TextCase cases[] = {
            { ParamIDs::frequency, { 20.0f, 440.0f, 1000.0f, 20000.0f } },
            { ParamIDs::level,     { -60.0f, -18.0f, -6.0f, 0.0f } },
            { ParamIDs::mix,       { 0.0f, 25.0f, 50.0f, 100.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (testCase.id) + " text settles: "
                                         + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstToneGeneratorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::waveform, 2.0f);
        setParameterValue (processor, ParamIDs::frequency, 440.0f);
        setParameterValue (processor, ParamIDs::level, -9.0f);
        setParameterValue (processor, ParamIDs::mix, 35.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstToneGeneratorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* waveform = restored.getValueTreeState().getParameter (ParamIDs::waveform);
        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::frequency);
        auto* level = restored.getValueTreeState().getParameter (ParamIDs::level);
        auto* mix = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (waveform->convertFrom0to1 (waveform->getValue()) - 2.0f) < 0.1f,
               "the waveform survives a state round-trip");
        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 440.0f) < 1.0f,
               "the frequency survives a state round-trip");
        check (std::abs (level->convertFrom0to1 (level->getValue()) + 9.0f) < 0.1f,
               "the level survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 35.0f) < 0.5f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide with each other at the smallest allowed size.
    {
        MyFirstToneGeneratorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstToneGeneratorAudioProcessorEditor> editor (
            static_cast<MyFirstToneGeneratorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 340);

            auto* waveformBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("waveformBox"));
            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* levelSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("levelSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (waveformBox != nullptr, "the waveform selector is there");
            check (frequencySlider != nullptr && levelSlider != nullptr && mixSlider != nullptr,
                   "the frequency, level and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 340,
                   "560x340 is the smallest size the layout allows");

            if (frequencySlider != nullptr && levelSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 440.0f);
                setParameterValue (editorProcessor, ParamIDs::level, -9.0f);

                check (std::abs (frequencySlider->getValue() - 440.0) < 1.0,
                       "the frequency parameter reaches its knob");
                check (std::abs (levelSlider->getValue() + 9.0) < 0.1,
                       "the level parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (levelSlider->getBounds())
                           && ! levelSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
