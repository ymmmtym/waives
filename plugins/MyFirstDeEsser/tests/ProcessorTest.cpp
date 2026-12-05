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

    void setParameterValue (MyFirstDeEsserAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeEsserAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeEsserAudioProcessor& processor,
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

    void setCommonValues (MyFirstDeEsserAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::split, 5000.0f);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 0.5f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);
        setParameterValue (processor, ParamIDs::listen, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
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
    // With the threshold at the top of its range nothing crosses it, so the
    // split bands have to recombine into the original signal exactly.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::split, 4000.0f);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "with no reduction the split bands recombine into the input");
    }

    //==========================================================================
    // A signal well below the split stays in the low band, so heavy reduction
    // on the high band must not touch it.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::threshold, -50.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);

        auto warmup = makeSine (120.0, 0.3, 0.9f);
        processAll (processor, warmup);

        auto buffer = makeSine (120.0, 0.5, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change) < 0.01,
               "a signal below the split is left alone by heavy reduction");
    }

    //==========================================================================
    // Sibilance above the split is the only part that comes down.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);

        auto warmup = makeSine (10000.0, 0.3);
        processAll (processor, warmup);

        auto buffer = makeSine (10000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 8.0, "sibilance above the split is reduced");
    }

    //==========================================================================
    // RANGE caps how far the high band can be pulled down.
    {
        MyFirstDeEsserAudioProcessor limited;
        MyFirstDeEsserAudioProcessor open;

        prepare (limited);
        prepare (open);

        for (auto* processor : { &limited, &open })
        {
            setCommonValues (*processor);
            setParameterValue (*processor, ParamIDs::threshold, -60.0f);
            setParameterValue (*processor, ParamIDs::ratio, 20.0f);
        }

        setParameterValue (limited, ParamIDs::range, 6.0f);
        setParameterValue (open, ParamIDs::range, 24.0f);

        auto limitedBuffer = makeSine (10000.0, 0.5);
        auto openBuffer = limitedBuffer;
        const auto reference = limitedBuffer;

        processAll (limited, limitedBuffer);
        processAll (open, openBuffer);

        const auto limitedReduction = tailRmsDb (reference, 0) - tailRmsDb (limitedBuffer, 0);
        const auto openReduction = tailRmsDb (reference, 0) - tailRmsDb (openBuffer, 0);

        check (openReduction > limitedReduction + 3.0,
               "a larger range allows more gain reduction");
        check (limitedReduction > 1.0, "the range still allows some reduction");
    }

    //==========================================================================
    // LISTEN solos the band being de-essed, which is how the split and
    // threshold are found by ear.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        auto warmup = makeSine (120.0, 0.3, 0.9f);
        processAll (processor, warmup);

        auto buffer = makeSine (120.0, 0.5, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        // The split is complementary (high = input - low), so the low band can
        // only cancel down to the phase difference between the two paths:
        // about -27 dB for 120 Hz against a 5 kHz split. It is not silence.
        const auto attenuation = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);
        const auto message = "listen removes the band below the split ("
                             + juce::String (attenuation, 1) + " dB down)";

        check (attenuation > 20.0, message.toRawUTF8());
    }

    //==========================================================================
    // ... and it leaves the band above the split alone.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        auto warmup = makeSine (10000.0, 0.3);
        processAll (processor, warmup);

        auto buffer = makeSine (10000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change) < 3.0,
               "listen keeps the band above the split");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto buffer = makeSine (10000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);

        auto warmup = makeSine (10000.0, 0.3);
        processAll (processor, warmup);

        auto buffer = makeSine (10000.0, 0.5);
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
    // Attack time has to change how fast the detector clamps down.
    {
        MyFirstDeEsserAudioProcessor fast;
        MyFirstDeEsserAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
        {
            setCommonValues (*processor);
            setParameterValue (*processor, ParamIDs::threshold, -30.0f);
        }

        setParameterValue (fast, ParamIDs::attack, 0.1f);
        setParameterValue (slow, ParamIDs::attack, 50.0f);

        auto fastBuffer = makeSine (10000.0, 0.01);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getGainReductionDb() > slow.getGainReductionDb() + 1.0f,
               "a fast attack reduces gain sooner than a slow one");
    }

    //==========================================================================
    // Detection is per channel, so a loud left side does not pull a quiet right
    // side down (the opposite of the stereo-linked bus compressor).
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);
        setParameterValue (processor, ParamIDs::threshold, -10.0f);

        juce::AudioBuffer<float> warmup (2, (int) (sampleRate * 0.3));
        fillWithSine (warmup, 10000.0, sampleRate);
        warmup.applyGain (0, 0, warmup.getNumSamples(), 0.9f);
        warmup.applyGain (1, 0, warmup.getNumSamples(), 0.1f);
        processAll (processor, warmup);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 10000.0, sampleRate);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 0.9f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto leftGainDb  = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);
        const auto rightGainDb = tailRmsDb (buffer, 1) - tailRmsDb (reference, 1);

        check (leftGainDb < -5.0, "the loud channel is de-essed");
        check (std::abs (rightGainDb) < 0.1, "the quiet channel is left alone");
    }

    //==========================================================================
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setCommonValues (processor);

        auto buffer = makeSine (10000.0, 0.5);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 3.0f, "the meter reports the gain reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDeEsserAudioProcessor processor;

        for (const auto* id : { ParamIDs::split, ParamIDs::attack, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 1.0f, 99.96f, 150.0f, 999.94f, 999.99f, 1000.0f, 5999.9f })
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
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::split, 7400.0f);
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::ratio, 7.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeEsserAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* split = restored.getValueTreeState().getParameter (ParamIDs::split);
        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* ratio = restored.getValueTreeState().getParameter (ParamIDs::ratio);

        check (std::abs (split->convertFrom0to1 (split->getValue()) - 7400.0f) < 1.0f,
               "the split survives a state round-trip");
        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (ratio->convertFrom0to1 (ratio->getValue()) - 7.0f) < 0.1f,
               "the ratio survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstDeEsserAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDeEsserAudioProcessorEditor> editor (
            static_cast<MyFirstDeEsserAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 420);

            auto* splitSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("splitSlider"));
            auto* ratioSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("ratioSlider"));
            auto* rangeSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rangeSlider"));

            check (splitSlider != nullptr && ratioSlider != nullptr && rangeSlider != nullptr,
                   "the split, ratio and range knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 420,
                   "700x420 is the smallest size the layout allows");

            if (splitSlider != nullptr && ratioSlider != nullptr && rangeSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::split, 7500.0f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 8.5f);

                check (std::abs (splitSlider->getValue() - 7500.0) < 1.0,
                       "the split parameter reaches its knob");
                check (std::abs (ratioSlider->getValue() - 8.5) < 0.01,
                       "the ratio parameter reaches its knob");

                check (! splitSlider->getBounds().intersects (rangeSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
