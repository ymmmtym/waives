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

    void setParameterValue (MyFirstAutoGainAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoGainAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoGainAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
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

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }
}

int main()
{
    //==========================================================================
    // A quiet signal is lifted to the target once the detector settles.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::attack, 20.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 3.0, 0.1f);
        processAll (processor, buffer);

        const auto output = tailRmsDb (buffer, 0);

        check (std::abs (output - (-18.0)) < 0.5,
               "a quiet signal settles on the target level");
    }

    //==========================================================================
    // A loud signal is pulled down to the same target.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::attack, 20.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);

        auto buffer = makeSine (440.0, 3.0, 1.0f);
        processAll (processor, buffer);

        const auto output = tailRmsDb (buffer, 0);

        check (std::abs (output - (-18.0)) < 0.5,
               "a loud signal settles on the target level");
    }

    //==========================================================================
    // The gain limit caps how much a very quiet signal is lifted.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, 0.0f);
        setParameterValue (processor, ParamIDs::maxGain, 6.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::attack, 20.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);

        auto buffer = makeSine (440.0, 3.0, 0.0031623f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb - 6.0) < 0.2,
               "the gain limit caps the boost at 6 dB");
    }

    //==========================================================================
    // Below the gate the gain holds at unity, so room noise is not lifted.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, 0.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -60.0f);

        auto buffer = makeSine (440.0, 1.0, 0.0001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "below the gate the signal passes through untouched");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the leveler is boosting.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (440.0, 0.5, 0.1f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstAutoGainAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);

        auto buffer = makeSine (440.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto warmup = makeSine (440.0, 0.5, 0.1f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto difference = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Stereo linking: one gain applies to both channels, so a loud left side
    // must lift the quiet right side by the same amount.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -30.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 3.0));
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.01f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto leftGainDb  = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);
        const auto rightGainDb = tailRmsDb (buffer, 1) - tailRmsDb (reference, 1);

        check (std::abs (leftGainDb - rightGainDb) < 0.05,
               "both channels receive the same gain");
    }

    //==========================================================================
    // The meters report the applied gain and the measured input level.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -18.0f);
        setParameterValue (processor, ParamIDs::maxGain, 24.0f);
        setParameterValue (processor, ParamIDs::gate, -90.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);

        auto buffer = makeSine (440.0, 3.0, 0.1f);
        processAll (processor, buffer);

        check (std::abs (processor.getCurrentGainDb() - 5.0f) < 0.5f,
               "the gain meter reports the boost");
        check (std::abs (processor.getInputLevelDb() - (-23.0f)) < 0.5f,
               "the level meter reports the input level");
    }

    //==========================================================================
    // Attack time has to change how fast the gain comes down.
    {
        MyFirstAutoGainAudioProcessor fast;
        MyFirstAutoGainAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
        {
            setParameterValue (*processor, ParamIDs::target, -30.0f);
            setParameterValue (*processor, ParamIDs::maxGain, 24.0f);
            setParameterValue (*processor, ParamIDs::gate, -90.0f);
            setParameterValue (*processor, ParamIDs::release, 400.0f);
        }

        setParameterValue (fast, ParamIDs::attack, 1.0f);
        setParameterValue (slow, ParamIDs::attack, 200.0f);

        auto fastBuffer = makeSine (440.0, 0.02, 1.0f);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getCurrentGainDb() < slow.getCurrentGainDb() - 5.0f,
               "a fast attack pulls the gain down sooner than a slow one");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstAutoGainAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::target, -27.5f);
        setParameterValue (processor, ParamIDs::maxGain, 9.0f);
        setParameterValue (processor, ParamIDs::mix, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstAutoGainAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* target = restored.getValueTreeState().getParameter (ParamIDs::target);
        auto* maxGain = restored.getValueTreeState().getParameter (ParamIDs::maxGain);
        auto* mix = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (target->convertFrom0to1 (target->getValue()) + 27.5f) < 0.1f,
               "the target survives a state round-trip");
        check (std::abs (maxGain->convertFrom0to1 (maxGain->getValue()) - 9.0f) < 0.1f,
               "the gain limit survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 70.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstAutoGainAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 1.0f, 19.96f, 20.0f, 199.94f, 199.99f, 200.0f })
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
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstAutoGainAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstAutoGainAudioProcessorEditor> editor (
            static_cast<MyFirstAutoGainAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 420);

            auto* targetSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("targetSlider"));
            auto* maxGainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("maxGainSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (targetSlider != nullptr && maxGainSlider != nullptr && mixSlider != nullptr,
                   "the target, max gain and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 420,
                   "700x420 is the smallest size the layout allows");

            if (targetSlider != nullptr && maxGainSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::target, -24.5f);
                setParameterValue (editorProcessor, ParamIDs::maxGain, 8.5f);

                check (std::abs (targetSlider->getValue() + 24.5) < 0.01,
                       "the target parameter reaches its knob");
                check (std::abs (maxGainSlider->getValue() - 8.5) < 0.01,
                       "the max gain parameter reaches its knob");

                check (! targetSlider->getBounds().intersects (maxGainSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
