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

        if (amplitude < 1.0f)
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -200.0);
    }

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    // A configuration that de-esses hard: the split sits well below the tone,
    // so almost all of the signal lands in the controlled band.
    void setAggressiveSettings (MyFirstDeEsserAudioProcessor& processor,
                                float frequency = 6000.0f)
    {
        setParameterValue (processor, ParamIDs::frequency, frequency);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::range, -24.0f);
        setParameterValue (processor, ParamIDs::attack, 0.5f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }
}

int main()
{
    //==========================================================================
    // Ratio 1:1 has no slope, and the complementary split reconstructs the
    // input, so the plugin must be transparent.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setAggressiveSettings (processor);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "ratio 1:1 passes the signal through unchanged");
    }

    //==========================================================================
    // A sibilant tone has to come down, and the meter has to see it.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);

        auto sibilant = makeSine (8000.0, 1.0);
        const auto sibilantReference = sibilant;
        processAll (processor, sibilant);

        const auto reduction = tailRmsDb (sibilantReference, 0) - tailRmsDb (sibilant, 0);

        check (reduction > 6.0, "an 8 kHz tone above the split is pulled down");
        check (processor.getGainReductionDb() > 6.0f, "the meter reports the high-band reduction");
    }

    //==========================================================================
    // A tone below the split must be left alone, even with the same settings.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);

        auto low = makeSine (300.0, 1.0);
        const auto lowReference = low;
        processAll (processor, low);

        const auto change = std::abs (tailRmsDb (low, 0) - tailRmsDb (lowReference, 0));

        check (change < 0.05, "a 300 Hz tone below the split is untouched");
    }

    //==========================================================================
    // Range is the deepest reduction the high band may receive, whatever the
    // ratio and threshold ask for.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);
        setParameterValue (processor, ParamIDs::range, -6.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);

        auto buffer = makeSine (8000.0, 1.0);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 4.5f && peak < 6.5f, "range caps the reduction at 6 dB");
    }

    //==========================================================================
    // Mix 0 % is the dry signal even while the detector is reducing.
    {
        MyFirstDeEsserAudioProcessor processor;
        setAggressiveSettings (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // Listen outputs only the controlled high band, so a low tone almost
    // disappears while a high tone stays audible.
    {
        MyFirstDeEsserAudioProcessor processor;
        setAggressiveSettings (processor, 8000.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);
        prepare (processor);

        auto low = makeSine (200.0, 1.0);
        const auto lowReference = low;
        processAll (processor, low);

        check (tailRmsDb (low, 0) < tailRmsDb (lowReference, 0) - 25.0,
               "listen removes the low band from the output");

        auto high = makeSine (12000.0, 1.0);
        processAll (processor, high);

        check (tailRmsDb (high, 0) > -30.0, "listen keeps the high band audible");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstDeEsserAudioProcessor processor;
        setAggressiveSettings (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);

        auto buffer = makeSine (8000.0, 0.5);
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
    // The meter holds the peak until it is read, then resets.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);

        auto buffer = makeSine (8000.0, 0.5);
        processAll (processor, buffer);

        check (processor.getGainReductionDb() > 3.0f, "the meter reports the gain reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Attack time has to change how fast the high band clamps down.
    {
        MyFirstDeEsserAudioProcessor fast;
        MyFirstDeEsserAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
            setAggressiveSettings (*processor);

        setParameterValue (fast, ParamIDs::attack, 0.1f);
        setParameterValue (slow, ParamIDs::attack, 50.0f);

        auto fastBuffer = makeSine (8000.0, 0.01);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getGainReductionDb() > slow.getGainReductionDb() + 1.0f,
               "a fast attack reduces the high band sooner than a slow one");
    }

    //==========================================================================
    // Stereo linking: one gain applies to both channels, so a loud left side
    // must pull the quiet right side down by the same amount.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);
        setAggressiveSettings (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        fillWithSine (buffer, 8000.0, sampleRate);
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
        MyFirstDeEsserAudioProcessor processor;

        const auto checkSettles = [&processor] (const char* id,
                                                std::initializer_list<float> values)
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        };

        checkSettles (ParamIDs::frequency, { 2000.0f, 5999.9f, 6000.0f, 12345.6f, 16000.0f });
        checkSettles (ParamIDs::attack, { 0.1f, 0.104f, 3.0f, 49.99f, 50.0f });
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed: the first block must
    // not ramp down from the processed signal.
    {
        MyFirstDeEsserAudioProcessor processor;
        setAggressiveSettings (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (8000.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 7500.0f);
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::range, -18.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeEsserAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* range = restored.getValueTreeState().getParameter (ParamIDs::range);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (range->convertFrom0to1 (range->getValue()) + 18.0f) < 0.1f,
               "the range survives a state round-trip");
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
            editor->setSize (700, 440);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* listenButton = editor->findChildWithID ("listenButton");

            check (frequencySlider != nullptr && thresholdSlider != nullptr && mixSlider != nullptr,
                   "the frequency, threshold and mix knobs are there");
            check (listenButton != nullptr, "the listen button is there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 440,
                   "700x440 is the smallest size the layout allows");

            if (frequencySlider != nullptr && thresholdSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::frequency, 7500.0f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (frequencySlider->getValue() - 7500.0) < 0.5,
                       "the frequency parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (thresholdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
