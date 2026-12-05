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

    void setParameterValue (MyFirstPhaserAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPhaserAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstPhaserAudioProcessor& processor,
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

        if (amplitude != 1.0f)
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

    double differenceRms (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        double sum = 0.0;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = 0; i < a.getNumSamples(); ++i)
            {
                const auto difference = (double) a.getSample (channel, i) - (double) b.getSample (channel, i);
                sum += difference * difference;
            }

        return std::sqrt (sum / (double) (a.getNumChannels() * a.getNumSamples()));
    }
}

int main()
{
    //==========================================================================
    // Mix at 0 % is the dry signal even while the phaser is sweeping.
    {
        MyFirstPhaserAudioProcessor processor;

        // Set before prepareToPlay so the wet smoother starts at 0 rather than
        // ramping down from the default mix.
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstPhaserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.05);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstPhaserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Depth has to change the sweep: the same input must produce a different
    // signal once the LFO is allowed to move the notches.
    {
        MyFirstPhaserAudioProcessor still;
        MyFirstPhaserAudioProcessor sweeping;

        prepare (still);
        prepare (sweeping);

        for (auto* processor : { &still, &sweeping })
        {
            setParameterValue (*processor, ParamIDs::rate, 3.0f);
            setParameterValue (*processor, ParamIDs::feedback, 40.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (still, ParamIDs::depth, 0.0f);
        setParameterValue (sweeping, ParamIDs::depth, 100.0f);

        auto stillBuffer = makeSine (440.0, 0.5);
        auto sweepingBuffer = stillBuffer;

        processAll (still, stillBuffer);
        processAll (sweeping, sweepingBuffer);

        check (differenceRms (stillBuffer, sweepingBuffer) > 0.01,
               "depth changes the output of the phaser");
    }

    //==========================================================================
    // High feedback with a full-depth sweep has to stay finite and bounded.
    {
        MyFirstPhaserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 8.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 95.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0, 0.9f);
        processAll (processor, buffer);

        check (std::isfinite (buffer.getMagnitude (0, buffer.getNumSamples())),
               "full feedback stays finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 30.0f,
               "full feedback stays bounded");
    }

    //==========================================================================
    // Both channels share one LFO, so identical input stays identical.
    {
        MyFirstPhaserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        bool channelsMatch = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > 1.0e-6f)
                channelsMatch = false;

        check (channelsMatch, "identical input keeps the channels identical");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstPhaserAudioProcessor processor;

        for (const auto* id : { ParamIDs::rate, ParamIDs::depth, ParamIDs::feedback, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.05f, 0.5f, 3.3f, 8.0f, 50.0f, 95.0f, 100.0f })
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
        MyFirstPhaserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 1.25f);
        setParameterValue (processor, ParamIDs::depth, 72.0f);
        setParameterValue (processor, ParamIDs::feedback, 55.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstPhaserAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* rate = restored.getValueTreeState().getParameter (ParamIDs::rate);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);

        check (std::abs (rate->convertFrom0to1 (rate->getValue()) - 1.25f) < 0.01f,
               "the rate survives a state round-trip");
        check (std::abs (depth->convertFrom0to1 (depth->getValue()) - 72.0f) < 0.1f,
               "the depth survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstPhaserAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstPhaserAudioProcessorEditor> editor (
            static_cast<MyFirstPhaserAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 380);

            auto* rateSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rateSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr,
                   "the rate, depth and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 380,
                   "620x380 is the smallest size the layout allows");

            if (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::rate, 1.75f);
                setParameterValue (editorProcessor, ParamIDs::depth, 33.0f);

                check (std::abs (rateSlider->getValue() - 1.75) < 0.01,
                       "the rate parameter reaches its knob");
                check (std::abs (depthSlider->getValue() - 33.0) < 0.01,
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
