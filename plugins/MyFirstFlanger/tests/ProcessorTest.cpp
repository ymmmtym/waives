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

    void setParameterValue (MyFirstFlangerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstFlangerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFlangerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int index = 0;
        float peak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = std::abs (buffer.getSample (channel, i));

            if (value > peak)
            {
                peak = value;
                index = i;
            }
        }

        return index;
    }

    void setFlangerDefaults (MyFirstFlangerAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::rate, 0.5f);
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::manual, 3.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::stereo, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // With no depth the delay is fixed, so an impulse comes back at MANUAL.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);

        prepare (processor);

        auto buffer = makeImpulse (0.1);
        processAll (processor, buffer);

        const auto expected = (int) std::lround (3.0 * 0.001 * sampleRate);
        const auto peak = peakIndex (buffer, 0);

        check (std::abs (peak - expected) <= 1,
               "an impulse comes back at the manual delay (3 ms)");
    }

    //==========================================================================
    // Mix 0 is a true dry path, even while the delay line is running.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 80.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "mix 0 passes the signal through unchanged");
    }

    //==========================================================================
    // Feedback repeats the delayed signal.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);
        setParameterValue (processor, ParamIDs::manual, 2.0f);
        setParameterValue (processor, ParamIDs::feedback, 80.0f);

        prepare (processor);

        auto buffer = makeImpulse (0.05);
        processAll (processor, buffer);

        const auto delay = (int) std::lround (2.0 * 0.001 * sampleRate);

        check (buffer.getSample (0, delay) > 0.9f,
               "the first repeat is at the manual delay");
        check (buffer.getSample (0, 2 * delay) > 0.7f,
               "80 % feedback repeats the signal again");
        check (buffer.getSample (0, 3 * delay) > 0.5f,
               "the feedback repeats keep decaying");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (440.0, 1.0);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // The stereo switch offsets the right channel's LFO.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::stereo, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        processAll (processor, buffer);

        const auto* left  = buffer.getReadPointer (0);
        const auto* right = buffer.getReadPointer (1);

        bool channelsDiffer = false;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            channelsDiffer = channelsDiffer || std::abs (left[i] - right[i]) > 1.0e-4f;

        check (channelsDiffer, "stereo mode makes the left and right sweeps differ");
    }

    //==========================================================================
    // Maximum feedback must not run away or produce a non-finite sample.
    {
        MyFirstFlangerAudioProcessor processor;
        setFlangerDefaults (processor);
        setParameterValue (processor, ParamIDs::rate, 5.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 95.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 5.0);
        processAll (processor, buffer);

        bool finiteAndBounded = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finiteAndBounded = finiteAndBounded && std::isfinite (samples[i])
                                   && std::abs (samples[i]) <= 4.0001f;
        }

        check (finiteAndBounded, "95 % feedback stays finite and bounded");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstFlangerAudioProcessor processor;

        for (const auto* id : { ParamIDs::rate, ParamIDs::manual })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.05f, 0.5f, 2.0f, 4.99f, 5.0f })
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
    // State round-trip.
    {
        MyFirstFlangerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::manual, 4.0f);
        setParameterValue (processor, ParamIDs::feedback, -50.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstFlangerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* rate = restored.getValueTreeState().getParameter (ParamIDs::rate);
        auto* manual = restored.getValueTreeState().getParameter (ParamIDs::manual);
        auto* feedback = restored.getValueTreeState().getParameter (ParamIDs::feedback);

        check (std::abs (rate->convertFrom0to1 (rate->getValue()) - 2.0f) < 0.01f,
               "the rate survives a state round-trip");
        check (std::abs (manual->convertFrom0to1 (manual->getValue()) - 4.0f) < 0.01f,
               "the manual delay survives a state round-trip");
        check (std::abs (feedback->convertFrom0to1 (feedback->getValue()) + 50.0f) < 0.1f,
               "the feedback survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstFlangerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstFlangerAudioProcessorEditor> editor (
            static_cast<MyFirstFlangerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 420);

            auto* rateSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rateSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr,
                   "the rate, depth and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 420,
                   "700x420 is the smallest size the layout allows");

            if (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::rate, 3.0f);
                setParameterValue (editorProcessor, ParamIDs::depth, 75.0f);

                check (std::abs (rateSlider->getValue() - 3.0) < 0.01,
                       "the rate parameter reaches its knob");
                check (std::abs (depthSlider->getValue() - 75.0) < 0.01,
                       "the depth parameter reaches its knob");

                check (! rateSlider->getBounds().intersects (depthSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
