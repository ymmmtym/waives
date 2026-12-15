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

    void setParameterValue (MyFirstOptoCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstOptoCompressorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstOptoCompressorAudioProcessor& processor,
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

    void setCompression (MyFirstOptoCompressorAudioProcessor& processor,
                         float threshold, float ratio, float attack, float release)
    {
        setParameterValue (processor, ParamIDs::threshold, threshold);
        setParameterValue (processor, ParamIDs::ratio, ratio);
        setParameterValue (processor, ParamIDs::attack, attack);
        setParameterValue (processor, ParamIDs::release, release);
        setParameterValue (processor, ParamIDs::emphasis, 0.0f);
        setParameterValue (processor, ParamIDs::makeup, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // Ratio 1:1 is mathematically transparent, and the unity gain has to be
    // exact rather than merely close.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -40.0f, 1.0f, 1.0f, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "ratio 1:1 passes the signal through unchanged");
    }

    //==========================================================================
    // A 4:1 ratio with the threshold at -20 dBFS must reduce a -6 dBFS peak
    // sine by about 10.5 dB once the detector has settled.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -20.0f, 4.0f, 1.0f, 500.0f);

        auto buffer = makeSine (440.0, 3.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 9.5 && reduction < 11.5,
               "4:1 above -20 dBFS reduces the level by about 10.5 dB");
    }

    //==========================================================================
    // Makeup gain is applied after the compressor, so 6 dB must double the
    // signal when no compression is happening.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -40.0f, 1.0f, 1.0f, 100.0f);
        setParameterValue (processor, ParamIDs::makeup, 6.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of makeup doubles the output level");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the detector is compressing.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -30.0f, 10.0f, 0.5f, 100.0f);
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
        MyFirstOptoCompressorAudioProcessor processor;
        setCompression (processor, -30.0f, 10.0f, 0.5f, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstOptoCompressorAudioProcessor processor;
        setCompression (processor, -30.0f, 10.0f, 0.5f, 100.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup, true);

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
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -30.0f, 10.0f, 0.5f, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 3.0f, "the meter reports the gain reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Attack time has to change how fast the detector clamps down.
    {
        MyFirstOptoCompressorAudioProcessor fast;
        MyFirstOptoCompressorAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        setCompression (fast, -30.0f, 10.0f, 0.5f, 100.0f);
        setCompression (slow, -30.0f, 10.0f, 50.0f, 100.0f);

        auto fastBuffer = makeSine (440.0, 0.01);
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
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -30.0f, 8.0f, 0.5f, 100.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        fillWithSine (buffer, 440.0, sampleRate);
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
    // Emphasis is a high shelf in the sidechain, so a high-frequency tone must
    // trigger more reduction than a low-frequency tone at the same level.
    {
        MyFirstOptoCompressorAudioProcessor low;
        MyFirstOptoCompressorAudioProcessor high;

        prepare (low);
        prepare (high);

        setCompression (low, -20.0f, 4.0f, 1.0f, 200.0f);
        setCompression (high, -20.0f, 4.0f, 1.0f, 200.0f);
        setParameterValue (low, ParamIDs::emphasis, 100.0f);
        setParameterValue (high, ParamIDs::emphasis, 100.0f);

        auto lowBuffer = makeSine (200.0, 0.5);
        auto highBuffer = makeSine (8000.0, 0.5);

        processAll (low, lowBuffer);
        processAll (high, highBuffer);

        const auto lowReduction = low.getGainReductionDb();
        const auto highReduction = high.getGainReductionDb();

        check (highReduction > lowReduction + 4.0f,
               "sidechain emphasis compresses high frequencies more than low ones");
    }

    //==========================================================================
    // Release has to recover the detector after the loud signal stops, or the
    // next quiet passage would stay ducked.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setCompression (processor, -30.0f, 10.0f, 0.5f, 50.0f);

        auto loud = makeSine (440.0, 0.5);
        processAll (processor, loud);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 3.0));
        silence.clear();
        processAll (processor, silence);

        auto quiet = makeSine (440.0, 0.2, 0.01f);
        const auto reference = quiet;

        processAll (processor, quiet);

        const auto difference = std::abs (tailRmsDb (quiet, 0) - tailRmsDb (reference, 0));

        check (difference < 0.1, "the detector recovers after the loud signal stops");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstOptoCompressorAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };
        const Case cases[] = {
            { ParamIDs::attack,  { 0.5f, 9.99f, 10.0f, 49.99f, 50.0f } },
            { ParamIDs::release, { 50.0f, 99.96f, 150.0f, 999.94f, 999.99f, 1000.0f, 2000.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (testCase.id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed, even with full makeup
    // gain: the first block must not ramp down from it.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        setCompression (processor, -30.0f, 1.0f, 1.0f, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::makeup, 24.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstOptoCompressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::ratio, 7.0f);
        setParameterValue (processor, ParamIDs::emphasis, 55.0f);
        setParameterValue (processor, ParamIDs::makeup, 6.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstOptoCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* ratio = restored.getValueTreeState().getParameter (ParamIDs::ratio);
        auto* emphasis = restored.getValueTreeState().getParameter (ParamIDs::emphasis);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (ratio->convertFrom0to1 (ratio->getValue()) - 7.0f) < 0.1f,
               "the ratio survives a state round-trip");
        check (std::abs (emphasis->convertFrom0to1 (emphasis->getValue()) - 55.0f) < 0.1f,
               "the emphasis survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstOptoCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstOptoCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstOptoCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 440);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* emphasisSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("emphasisSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && emphasisSlider != nullptr && mixSlider != nullptr,
                   "the threshold, emphasis and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 440,
                   "700x440 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && emphasisSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::emphasis, 42.0f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (emphasisSlider->getValue() - 42.0) < 0.01,
                       "the emphasis parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
