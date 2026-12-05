// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <initializer_list>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstStereoWidenerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstStereoWidenerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstStereoWidenerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeStereo (double leftFrequency,
                                         double rightFrequency,
                                         double rightPhase,
                                         double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            left[i]  = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi
                                               * leftFrequency * i / sampleRate));
            right[i] = (float) (0.25 * std::sin (2.0 * juce::MathConstants<double>::pi
                                                * rightFrequency * i / sampleRate + rightPhase));
        }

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

    double differenceRms (const juce::AudioBuffer<float>& buffer)
    {
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto difference = (double) buffer.getSample (0, i)
                                    - (double) buffer.getSample (1, i);
            sum += difference * difference;
        }

        return std::sqrt (sum / (double) buffer.getNumSamples());
    }
}

int main()
{
    //==========================================================================
    // Width 100 %, bass mono off, no trim and full mix is the identity, and it
    // has to be exact rather than merely close.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the neutral setting passes the signal through unchanged");
    }

    //==========================================================================
    // Width 200 % doubles the side signal, so the L - R difference doubles.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        prepare (processor);

        auto buffer = makeStereo (1000.0, 1000.0, 1.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto before = differenceRms (reference);
        const auto after = differenceRms (buffer);

        check (before > 0.01, "the test signal actually has a side component");
        check (std::abs (after / before - 2.0) < 0.01, "width 200 % doubles the side signal");
    }

    //==========================================================================
    // Width 0 % collapses both channels to the same (mid) signal.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        processAll (processor, buffer);

        float largestDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            largestDifference = juce::jmax (largestDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (largestDifference < 1.0e-6f, "width 0 % collapses the signal to mono");
    }

    //==========================================================================
    // Bass mono removes the low side signal but leaves the high side alone.
    {
        MyFirstStereoWidenerAudioProcessor lowProcessor;
        setParameterValue (lowProcessor, ParamIDs::bassMono, 300.0f);
        prepare (lowProcessor);

        auto lowBuffer = makeStereo (40.0, 40.0, juce::MathConstants<double>::pi, 1.0);
        const auto lowReference = lowBuffer;
        processAll (lowProcessor, lowBuffer);

        const auto lowRatio = tailRms (lowBuffer, 0) / tailRms (lowReference, 0);

        check (lowRatio < 0.3, "bass mono collapses 40 Hz side content");

        MyFirstStereoWidenerAudioProcessor highProcessor;
        setParameterValue (highProcessor, ParamIDs::bassMono, 300.0f);
        prepare (highProcessor);

        auto highBuffer = makeStereo (5000.0, 5000.0, juce::MathConstants<double>::pi, 1.0);
        const auto highReference = highBuffer;
        processAll (highProcessor, highBuffer);

        const auto highRatio = tailRms (highBuffer, 0) / tailRms (highReference, 0);

        check (highRatio > 0.95 && highRatio < 1.05,
               "bass mono leaves 5 kHz side content untouched");
    }

    //==========================================================================
    // Output trim is applied to the wet path, so -6 dB must halve the signal.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0))
                            - juce::Decibels::gainToDecibels (tailRms (reference, 0));

        check (std::abs (gainDb + 6.0) < 0.1, "output -6 dB halves the wet signal");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while widening and trim are active.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        auto warmup = makeStereo (440.0, 660.0, 0.7, 0.3);
        processAll (processor, warmup);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rms (buffer, 0, start, length)
                                          - rms (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Mono has no side signal, so width must not change it, but output still
    // applies.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0))
                            - juce::Decibels::gainToDecibels (tailRms (reference, 0));

        check (std::abs (gainDb - 6.0) < 0.1,
               "width is ignored on mono while output gain still applies");
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed, even with full trim.
    {
        MyFirstStereoWidenerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstStereoWidenerAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::width,    { 0.0f, 100.0f, 199.94f, 200.0f } },
            { ParamIDs::bassMono, { 0.0f, 1.0f, 120.0f, 300.0f } },
            { ParamIDs::output,   { -24.0f, 0.0f, 6.0f, 24.0f } },
            { ParamIDs::mix,      { 0.0f, 100.0f } },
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
        MyFirstStereoWidenerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::width, 150.0f);
        setParameterValue (processor, ParamIDs::bassMono, 120.0f);
        setParameterValue (processor, ParamIDs::output, -3.5f);
        setParameterValue (processor, ParamIDs::mix, 60.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstStereoWidenerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* width = restored.getValueTreeState().getParameter (ParamIDs::width);
        auto* bassMono = restored.getValueTreeState().getParameter (ParamIDs::bassMono);
        auto* output = restored.getValueTreeState().getParameter (ParamIDs::output);

        check (std::abs (width->convertFrom0to1 (width->getValue()) - 150.0f) < 0.1f,
               "the width survives a state round-trip");
        check (std::abs (bassMono->convertFrom0to1 (bassMono->getValue()) - 120.0f) < 0.1f,
               "the bass mono frequency survives a state round-trip");
        check (std::abs (output->convertFrom0to1 (output->getValue()) + 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstStereoWidenerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstStereoWidenerAudioProcessorEditor> editor (
            static_cast<MyFirstStereoWidenerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (600, 340);

            auto* widthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("widthSlider"));
            auto* bassMonoSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("bassMonoSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (widthSlider != nullptr && bassMonoSlider != nullptr && mixSlider != nullptr,
                   "the width, bass mono and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 600
                       && constrainer->getMinimumHeight() == 340,
                   "600x340 is the smallest size the layout allows");

            if (widthSlider != nullptr && bassMonoSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::width, 150.0f);
                setParameterValue (editorProcessor, ParamIDs::bassMono, 80.0f);

                check (std::abs (widthSlider->getValue() - 150.0) < 0.01,
                       "the width parameter reaches its knob");
                check (std::abs (bassMonoSlider->getValue() - 80.0) < 0.01,
                       "the bass mono parameter reaches its knob");

                check (! widthSlider->getBounds().intersects (bassMonoSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
