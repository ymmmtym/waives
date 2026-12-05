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

    void setParameterValue (MyFirstDynamicEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDynamicEQAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDynamicEQAudioProcessor& processor,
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

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    void setCommonParameters (MyFirstDynamicEQAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::q, 1.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // A band that never reaches the threshold must not colour the signal at
    // all: the bell is switched out, so this is bit-exact rather than close.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.05f);   // about -26 dBFS peak
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a band below the threshold passes unchanged");
    }

    //==========================================================================
    // A loud tone at the band centre has to come down by roughly the ratio
    // would predict, once the detector has settled.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);

        auto buffer = makeSine (1000.0, 2.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 10.0 && reduction < 24.0,
               "a loud tone at the centre is reduced by the band");
    }

    //==========================================================================
    // The same loud tone well outside the band must be left alone.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::frequency, 5000.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);

        auto buffer = makeSine (100.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "a tone outside the band is not reduced");
    }

    //==========================================================================
    // Range caps the reduction: at 6 dB the band cannot go lower than -6 dB.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::range, 6.0f);

        auto buffer = makeSine (1000.0, 2.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (std::abs (reduction - 6.0) < 0.5, "range limits the maximum attenuation");
    }

    //==========================================================================
    // Ratio 1:1 is transparent and must stay bit-exact.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "ratio 1:1 passes the signal through unchanged");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the band is being reduced.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (1000.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (1000.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);

        auto warmup = makeSine (1000.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (1000.0, 0.5);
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
    // The reduction meter holds the peak until it is read, then resets.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);

        auto buffer = makeSine (1000.0, 0.5);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 3.0f, "the meter reports the band reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Attack time has to change how fast the detector clamps down.
    {
        MyFirstDynamicEQAudioProcessor fast;
        MyFirstDynamicEQAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
        {
            setCommonParameters (*processor);
            setParameterValue (*processor, ParamIDs::threshold, -30.0f);
            setParameterValue (*processor, ParamIDs::ratio, 10.0f);
        }

        setParameterValue (fast, ParamIDs::attack, 0.5f);
        setParameterValue (slow, ParamIDs::attack, 100.0f);

        auto fastBuffer = makeSine (1000.0, 0.01);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getGainReductionDb() > slow.getGainReductionDb() + 1.0f,
               "a fast attack reduces gain sooner than a slow one");
    }

    //==========================================================================
    // Stereo linking: one gain applies to both channels, so a loud left side
    // must pull the quiet right side down by the same amount.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setCommonParameters (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 1.0f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto leftGainDb  = rmsDb (buffer, 0, start, length) - rmsDb (reference, 0, start, length);
        const auto rightGainDb = rmsDb (buffer, 1, start, length) - rmsDb (reference, 1, start, length);

        check (std::abs (leftGainDb - rightGainDb) < 0.05,
               "both channels receive the same gain reduction");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDynamicEQAudioProcessor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::q,
                                ParamIDs::attack, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 20.0f, 999.9f, 1000.0f, 1049.9f, 5000.0f, 20000.0f })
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
    // A session saved with the bypass on starts bypassed, even with a hot
    // signal: the first block must not ramp in the wet path.
    {
        MyFirstDynamicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDynamicEQAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 2500.0f);
        setParameterValue (processor, ParamIDs::q, 3.0f);
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::range, 9.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDynamicEQAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::frequency);
        auto* q = restored.getValueTreeState().getParameter (ParamIDs::q);
        auto* range = restored.getValueTreeState().getParameter (ParamIDs::range);

        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 2500.0f) < 1.0f,
               "the frequency survives a state round-trip");
        check (std::abs (q->convertFrom0to1 (q->getValue()) - 3.0f) < 0.01f,
               "the Q survives a state round-trip");
        check (std::abs (range->convertFrom0to1 (range->getValue()) - 9.0f) < 0.1f,
               "the range survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstDynamicEQAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDynamicEQAudioProcessorEditor> editor (
            static_cast<MyFirstDynamicEQAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (720, 460);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (frequencySlider != nullptr && thresholdSlider != nullptr && mixSlider != nullptr,
                   "the frequency, threshold and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 720
                       && constrainer->getMinimumHeight() == 460,
                   "720x460 is the smallest size the layout allows");

            if (frequencySlider != nullptr && thresholdSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 2500.0f);
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);

                check (std::abs (frequencySlider->getValue() - 2500.0) < 1.0,
                       "the frequency parameter reaches its knob");
                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (thresholdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
