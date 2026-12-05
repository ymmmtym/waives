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

    void setParameterValue (MyFirstGainUtilityAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstGainUtilityAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstGainUtilityAudioProcessor& processor,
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

    void setDefaults (MyFirstGainUtilityAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::inputTrim, 0.0f);
        setParameterValue (processor, ParamIDs::outputTrim, 0.0f);
        setParameterValue (processor, ParamIDs::polarity, 0.0f);
        setParameterValue (processor, ParamIDs::bassMono, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // The default setting is a true bypass: both trims at 0 dB, no polarity
    // inversion and the mono maker off.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the default setting passes the signal through unchanged");
    }

    //==========================================================================
    // Input and output trim add up, and either one alone must hit its gain
    // exactly.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::inputTrim, 6.0f);
        setParameterValue (processor, ParamIDs::outputTrim, -6.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb) < 0.01, "+6 dB in and -6 dB out cancel exactly");
    }

    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::outputTrim, -12.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb + 12.0) < 0.02, "-12 dB of output trim is a 12 dB cut");
    }

    //==========================================================================
    // Polarity inversion flips every sample and nothing else.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::polarity, 1.0f);

        // The inversion ramps over 20 ms, so let the smoother arrive first.
        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        auto expected = buffer;
        expected.applyGain (-1.0f);

        processAll (processor, buffer);

        check (buffersMatch (buffer, expected), "polarity inversion negates the signal");
    }

    //==========================================================================
    // Bass mono: a low tone that lives only in the left channel has to appear
    // in the right channel too.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::bassMono, 200.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 2.0));
        fillWithSine (buffer, 60.0, sampleRate);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.0f);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 0.5f);

        processAll (processor, buffer);

        const auto leftDb  = tailRmsDb (buffer, 0);
        const auto rightDb = tailRmsDb (buffer, 1);

        // The mono sum is the average of the two channels, so a tone that lives
        // only in the left channel arrives 6 dB lower on both sides. The split
        // is a gentle second-order low-pass, so the high band still carries a
        // little of the tone and the two levels are not bit-identical.
        check (rightDb > -18.0, "the 60 Hz tone is summed into the right channel");
        check (std::abs (leftDb - rightDb) < 2.0, "both channels carry the same bass level");
    }

    //==========================================================================
    // The mono maker must leave everything above the split alone, so a high
    // tone that lives only in the left channel stays there.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::bassMono, 200.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 2.0));
        fillWithSine (buffer, 5000.0, sampleRate);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.0f);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 0.5f);

        processAll (processor, buffer);

        check (tailRmsDb (buffer, 0) > -10.0, "the 5 kHz tone stays in the left channel");
        check (tailRmsDb (buffer, 1) < -50.0, "the 5 kHz tone does not leak into the right channel");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::inputTrim, 18.0f);
        setParameterValue (processor, ParamIDs::polarity, 1.0f);
        setParameterValue (processor, ParamIDs::bassMono, 200.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        setParameterValue (processor, ParamIDs::inputTrim, 18.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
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
        MyFirstGainUtilityAudioProcessor processor;

        for (const auto* id : { ParamIDs::inputTrim, ParamIDs::outputTrim })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { -24.0f, -0.04f, 0.04f, 24.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }

        auto* bassMono = processor.getValueTreeState().getParameter (ParamIDs::bassMono);

        for (const auto value : { 0.0f, 60.0f, 400.0f })
        {
            const auto first = bassMono->getText (bassMono->convertTo0to1 (value), 32);
            const auto back = bassMono->convertFrom0to1 (bassMono->getValueForText (first));
            const auto second = bassMono->getText (bassMono->convertTo0to1 (back), 32);

            const auto message = juce::String (ParamIDs::bassMono) + " text settles: "
                                     + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstGainUtilityAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::inputTrim, -7.5f);
        setParameterValue (processor, ParamIDs::outputTrim, 3.5f);
        setParameterValue (processor, ParamIDs::bassMono, 150.0f);
        setParameterValue (processor, ParamIDs::polarity, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstGainUtilityAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* inputTrim = restored.getValueTreeState().getParameter (ParamIDs::inputTrim);
        auto* bassMono = restored.getValueTreeState().getParameter (ParamIDs::bassMono);
        auto* polarity = restored.getValueTreeState().getParameter (ParamIDs::polarity);

        check (std::abs (inputTrim->convertFrom0to1 (inputTrim->getValue()) + 7.5f) < 0.1f,
               "the input trim survives a state round-trip");
        check (std::abs (bassMono->convertFrom0to1 (bassMono->getValue()) - 150.0f) < 1.0f,
               "the bass mono frequency survives a state round-trip");
        check (polarity->getValue() > 0.5f, "the polarity switch survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstGainUtilityAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstGainUtilityAudioProcessorEditor> editor (
            static_cast<MyFirstGainUtilityAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            auto* inputSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("inputTrimSlider"));
            auto* outputSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputTrimSlider"));
            auto* bassMonoSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("bassMonoSlider"));

            check (inputSlider != nullptr && outputSlider != nullptr && bassMonoSlider != nullptr,
                   "the input, output and bass mono knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (inputSlider != nullptr && outputSlider != nullptr && bassMonoSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::inputTrim, -7.5f);
                setParameterValue (editorProcessor, ParamIDs::bassMono, 150.0f);

                check (std::abs (inputSlider->getValue() + 7.5) < 0.01,
                       "the input trim parameter reaches its knob");
                check (std::abs (bassMonoSlider->getValue() - 150.0) < 0.01,
                       "the bass mono parameter reaches its knob");

                check (! inputSlider->getBounds().intersects (outputSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
