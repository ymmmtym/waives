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

    void setParameterValue (MyFirstHarmonizerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstHarmonizerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstHarmonizerAudioProcessor& processor,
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

    // Hann-windowed single-bin DFT magnitude. Enough to prove where the energy
    // moved without pulling in a whole FFT.
    double toneMagnitude (const juce::AudioBuffer<float>& buffer, int channel,
                          double frequency, int start, int length)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0;
        double imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto window = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                      * (double) i / (double) (length - 1));
            const auto value = window * (double) buffer.getSample (channel, start + i);

            real += value * std::cos (omega * i);
            imaginary += value * std::sin (omega * i);
        }

        return std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    // Both voice levels at zero must leave the dry signal untouched.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::level1, 0.0f);
        setParameterValue (processor, ParamIDs::level2, 0.0f);
        setParameterValue (processor, ParamIDs::dry, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "zero voice levels pass the dry signal through unchanged");
    }

    //--------------------------------------------------------------------------
    // The dry knob scales the input even when both voices are silent.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::level1, 0.0f);
        setParameterValue (processor, ParamIDs::level2, 0.0f);
        setParameterValue (processor, ParamIDs::dry, 50.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb + 6.02f) < 0.1f, "dry 50 % lowers the input by 6 dB");
    }

    //--------------------------------------------------------------------------
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::level1, 100.0f);
        setParameterValue (processor, ParamIDs::interval1, 7.0f);
        prepare (processor);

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

    //--------------------------------------------------------------------------
    // Voice 1 an octave up moves 220 Hz to 440 Hz.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::interval1, 12.0f);
        setParameterValue (processor, ParamIDs::level1, 100.0f);
        setParameterValue (processor, ParamIDs::interval2, 0.0f);
        setParameterValue (processor, ParamIDs::level2, 0.0f);
        setParameterValue (processor, ParamIDs::dry, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.5);
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto shifted = toneMagnitude (buffer, 0, 440.0, start, length);
        const auto original = toneMagnitude (buffer, 0, 220.0, start, length);

        check (shifted > 10.0 * original, "voice 1 at +12 semitones moves 220 Hz to 440 Hz");
        check (peakMagnitude (buffer) < 1.5f, "an octave up does not run away");
    }

    //--------------------------------------------------------------------------
    // Voice 2 an octave down moves 220 Hz to 110 Hz.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::interval1, 0.0f);
        setParameterValue (processor, ParamIDs::level1, 0.0f);
        setParameterValue (processor, ParamIDs::interval2, -12.0f);
        setParameterValue (processor, ParamIDs::level2, 100.0f);
        setParameterValue (processor, ParamIDs::dry, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.5);
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto shifted = toneMagnitude (buffer, 0, 110.0, start, length);
        const auto original = toneMagnitude (buffer, 0, 220.0, start, length);

        check (shifted > 10.0 * original, "voice 2 at -12 semitones moves 220 Hz to 110 Hz");
    }

    //--------------------------------------------------------------------------
    // A silent dry and silent voices must produce silence, not a stuck delay.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::level1, 0.0f);
        setParameterValue (processor, ParamIDs::level2, 0.0f);
        setParameterValue (processor, ParamIDs::dry, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.3);
        processAll (processor, buffer);

        check (peakMagnitude (buffer) < 1.0e-6f, "dry 0 % with silent voices outputs silence");
    }

    //--------------------------------------------------------------------------
    // The output trim scales the harmony voices; 6 dB must double them.
    {
        auto render = [](float outputDb)
        {
            MyFirstHarmonizerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::interval1, 7.0f);
            setParameterValue (processor, ParamIDs::level1, 100.0f);
            setParameterValue (processor, ParamIDs::level2, 0.0f);
            setParameterValue (processor, ParamIDs::dry, 0.0f);
            setParameterValue (processor, ParamIDs::output, outputDb);
            prepare (processor);

            auto buffer = makeSine (440.0, 1.0);
            processAll (processor, buffer);
            return tailRmsDb (buffer, 0);
        };

        const auto gainDb = render (6.0f) - render (0.0f);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of output doubles the harmony level");
    }

    //--------------------------------------------------------------------------
    // Identical channels must stay identical: the read phase is shared.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::interval1, 5.0f);
        setParameterValue (processor, ParamIDs::interval2, -3.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 330.0, sampleRate);
        buffer.copyFrom (1, 0, buffer, 0, 0, buffer.getNumSamples());

        processAll (processor, buffer);

        bool identical = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > 1.0e-6f)
                identical = false;

        check (identical, "identical input channels produce identical output channels");
    }

    //--------------------------------------------------------------------------
    // An extreme square wave must not blow up the delay-line interpolation.
    {
        MyFirstHarmonizerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::interval1, 12.0f);
        setParameterValue (processor, ParamIDs::interval2, -12.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = (i / 32) % 2 == 0 ? 0.9f : -0.9f;
        }

        processAll (processor, buffer);

        check (isFinite (buffer) && peakMagnitude (buffer) < 4.0f,
               "an extreme square wave stays finite and bounded");
    }

    //--------------------------------------------------------------------------
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstHarmonizerAudioProcessor processor;

        for (const auto* id : { ParamIDs::interval1, ParamIDs::interval2 })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { -12.0f, -1.0f, 0.0f, 7.0f, 12.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //--------------------------------------------------------------------------
    // State round-trip.
    {
        MyFirstHarmonizerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::interval1, -5.0f);
        setParameterValue (processor, ParamIDs::interval2, 9.0f);
        setParameterValue (processor, ParamIDs::level2, 33.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstHarmonizerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* interval1 = restored.getValueTreeState().getParameter (ParamIDs::interval1);
        auto* interval2 = restored.getValueTreeState().getParameter (ParamIDs::interval2);
        auto* level2 = restored.getValueTreeState().getParameter (ParamIDs::level2);

        check (std::abs (interval1->convertFrom0to1 (interval1->getValue()) + 5.0f) < 0.01f,
               "voice 1 interval survives a state round-trip");
        check (std::abs (interval2->convertFrom0to1 (interval2->getValue()) - 9.0f) < 0.01f,
               "voice 2 interval survives a state round-trip");
        check (std::abs (level2->convertFrom0to1 (level2->getValue()) - 33.0f) < 0.1f,
               "voice 2 level survives a state round-trip");
    }

    //--------------------------------------------------------------------------
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstHarmonizerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstHarmonizerAudioProcessorEditor> editor (
            static_cast<MyFirstHarmonizerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 340);

            auto* interval1Slider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("interval1Slider"));
            auto* interval2Slider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("interval2Slider"));
            auto* drySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("drySlider"));

            check (interval1Slider != nullptr && interval2Slider != nullptr && drySlider != nullptr,
                   "the interval and dry knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 340,
                   "620x340 is the smallest size the layout allows");

            if (interval1Slider != nullptr && interval2Slider != nullptr && drySlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::interval1, 3.0f);
                setParameterValue (editorProcessor, ParamIDs::interval2, -7.0f);
                setParameterValue (editorProcessor, ParamIDs::dry, 42.0f);

                check (std::abs (interval1Slider->getValue() - 3.0) < 0.01,
                       "the voice 1 interval parameter reaches its knob");
                check (std::abs (interval2Slider->getValue() + 7.0) < 0.01,
                       "the voice 2 interval parameter reaches its knob");
                check (std::abs (drySlider->getValue() - 42.0) < 0.01,
                       "the dry parameter reaches its knob");

                check (! interval1Slider->getBounds().intersects (interval2Slider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
