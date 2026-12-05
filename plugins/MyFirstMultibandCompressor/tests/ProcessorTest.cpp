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

    void setParameterValue (MyFirstMultibandCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandCompressorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandCompressorAudioProcessor& processor,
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

        if (amplitude < 0.999f)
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

    void setAllRatios (MyFirstMultibandCompressorAudioProcessor& processor, float ratio)
    {
        setParameterValue (processor, ParamIDs::ratioLow, ratio);
        setParameterValue (processor, ParamIDs::ratioMid, ratio);
        setParameterValue (processor, ParamIDs::ratioHigh, ratio);
    }

    void setAllThresholds (MyFirstMultibandCompressorAudioProcessor& processor, float threshold)
    {
        setParameterValue (processor, ParamIDs::thresholdLow, threshold);
        setParameterValue (processor, ParamIDs::thresholdMid, threshold);
        setParameterValue (processor, ParamIDs::thresholdHigh, threshold);
    }
}

int main()
{
    //==========================================================================
    // With every ratio at 1:1 the crossover tree has to recombine flat. The
    // bands are all-pass, so a sine keeps its level (its phase may move).
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllThresholds (processor, -40.0f);
        setAllRatios (processor, 1.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto difference = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));

        check (difference < 0.05, "ratio 1:1 keeps the crossover sum at unity gain");
    }

    //==========================================================================
    // A loud low tone with only the low band compressing must lose roughly
    // (level - threshold) * (1 - 1/ratio) and leave the high band alone.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::crossoverLow, 200.0f);
        setParameterValue (processor, ParamIDs::crossoverHigh, 2000.0f);
        setAllThresholds (processor, -20.0f);
        setAllRatios (processor, 1.0f);
        setParameterValue (processor, ParamIDs::thresholdLow, -20.0f);
        setParameterValue (processor, ParamIDs::ratioLow, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (80.0, 3.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 9.0 && reduction < 17.0,
               "a loud 80 Hz tone is reduced by the low band");

        MyFirstMultibandCompressorAudioProcessor highProcessor;
        prepare (highProcessor);

        setParameterValue (highProcessor, ParamIDs::crossoverLow, 200.0f);
        setParameterValue (highProcessor, ParamIDs::crossoverHigh, 2000.0f);
        setAllThresholds (highProcessor, -20.0f);
        setAllRatios (highProcessor, 1.0f);
        setParameterValue (highProcessor, ParamIDs::thresholdLow, -20.0f);
        setParameterValue (highProcessor, ParamIDs::ratioLow, 4.0f);

        auto highBuffer = makeSine (5000.0, 1.0, 0.5f);
        const auto highReference = highBuffer;

        processAll (highProcessor, highBuffer);

        const auto highDifference = std::abs (tailRmsDb (highBuffer, 0)
                                              - tailRmsDb (highReference, 0));

        check (highDifference < 0.1, "a 5 kHz tone is untouched when only the low band compresses");
    }

    //==========================================================================
    // The mid band is the only one compressing a 1 kHz tone.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::crossoverLow, 200.0f);
        setParameterValue (processor, ParamIDs::crossoverHigh, 2000.0f);
        setAllThresholds (processor, 0.0f);
        setAllRatios (processor, 1.0f);
        setParameterValue (processor, ParamIDs::thresholdMid, -30.0f);
        setParameterValue (processor, ParamIDs::ratioMid, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        auto buffer = makeSine (1000.0, 3.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 10.0 && reduction < 20.0,
               "a 1 kHz tone is reduced by the mid band");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the bands are compressing.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllThresholds (processor, -30.0f);
        setAllRatios (processor, 10.0f);
        setParameterValue (processor, ParamIDs::attack, 0.5f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllThresholds (processor, -30.0f);
        setAllRatios (processor, 10.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllThresholds (processor, -30.0f);
        setAllRatios (processor, 10.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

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
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllThresholds (processor, -30.0f);
        setAllRatios (processor, 10.0f);
        setParameterValue (processor, ParamIDs::attack, 0.5f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 3.0f, "the meter reports the gain reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Output trim is applied after the bands are summed.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setAllRatios (processor, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of output trim doubles the output level");
    }

    //==========================================================================
    // Attack time has to change how fast the detector clamps down.
    {
        MyFirstMultibandCompressorAudioProcessor fast;
        MyFirstMultibandCompressorAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
        {
            setAllThresholds (*processor, -30.0f);
            setAllRatios (*processor, 10.0f);
            setParameterValue (*processor, ParamIDs::release, 100.0f);
        }

        setParameterValue (fast, ParamIDs::attack, 0.5f);
        setParameterValue (slow, ParamIDs::attack, 100.0f);

        auto fastBuffer = makeSine (440.0, 0.01);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getGainReductionDb() > slow.getGainReductionDb() + 1.0f,
               "a fast attack reduces gain sooner than a slow one");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMultibandCompressorAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::release,
                                ParamIDs::crossoverLow, ParamIDs::crossoverHigh })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 10.0f, 99.96f, 150.0f, 999.94f, 999.99f, 1000.0f, 2000.0f })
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
    // A session saved with the bypass on starts bypassed, even with full output
    // trim: the first block must not ramp down from it.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setAllRatios (processor, 1.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMultibandCompressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::crossoverLow, 150.0f);
        setParameterValue (processor, ParamIDs::thresholdMid, -33.0f);
        setParameterValue (processor, ParamIDs::ratioHigh, 7.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* crossover = restored.getValueTreeState().getParameter (ParamIDs::crossoverLow);
        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::thresholdMid);

        check (std::abs (crossover->convertFrom0to1 (crossover->getValue()) - 150.0f) < 0.1f,
               "the low crossover survives a state round-trip");
        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the mid threshold survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstMultibandCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMultibandCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstMultibandCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (780, 420);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdLowSlider"));
            auto* ratioSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("ratioMidSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && ratioSlider != nullptr && mixSlider != nullptr,
                   "the threshold, ratio and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 780
                       && constrainer->getMinimumHeight() == 420,
                   "780x420 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && ratioSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::thresholdLow, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::ratioMid, 8.5f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (ratioSlider->getValue() - 8.5) < 0.01,
                       "the ratio parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (ratioSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
