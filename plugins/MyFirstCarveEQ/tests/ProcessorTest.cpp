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

    void setParameterValue (MyFirstCarveEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    /** Parameters are set before prepareToPlay() on purpose: the smoothers then
        start on their targets, so the exact pass-through checks are bit-exact
        from the first sample instead of after a 20 ms ramp. */
    void prepare (MyFirstCarveEQAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    /** Enables the sidechain bus, so processBlock() expects four channels: the
        main pair followed by the key pair. */
    void prepareWithSidechain (MyFirstCarveEQAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);

        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());

        check (processor.setBusesLayout (layout),
               "a stereo main bus plus a stereo sidechain is accepted");

        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCarveEQAudioProcessor& processor,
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

    void fillSine (juce::AudioBuffer<float>& buffer, int channel, double frequency, float amplitude)
    {
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        auto* samples = buffer.getWritePointer (channel);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            samples[i] = amplitude * (float) std::sin (increment * (double) i);
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f,
                                       int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));

        for (int channel = 0; channel < numChannels; ++channel)
            fillSine (buffer, channel, frequency, amplitude);

        return buffer;
    }

    /** Main channels first, key channels last. A key amplitude of 0 leaves the
        key silent while the sidechain bus stays wired. */
    juce::AudioBuffer<float> makeKeyedBuffer (double mainFrequency, float mainAmplitude,
                                              double keyFrequency, float keyAmplitude,
                                              double seconds = 1.0)
    {
        juce::AudioBuffer<float> buffer (4, (int) (sampleRate * seconds));

        for (int channel = 0; channel < 2; ++channel)
            fillSine (buffer, channel, mainFrequency, mainAmplitude);

        for (int channel = 2; channel < 4; ++channel)
            fillSine (buffer, channel, keyFrequency, keyAmplitude);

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
        const auto start = (buffer.getNumSamples() * 6) / 10;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    // Every measurement uses 120 Hz: it is the low band's default centre and the
    // detector needs the same frequency to fire.
    constexpr double lowBandFrequency = 120.0;
    constexpr double highBandFrequency = 6000.0;

    void setCarveDefaults (MyFirstCarveEQAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::bandFrequency[0], (float) lowBandFrequency);
        setParameterValue (processor, ParamIDs::bandDepth[0], 12.0f);

        for (int band = 1; band < ParamIDs::numBands; ++band)
            setParameterValue (processor, ParamIDs::bandDepth[band], 0.0f);

        setParameterValue (processor, ParamIDs::threshold, -35.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }

    bool allSamplesFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (! std::isfinite (samples[i]))
                    return false;
            }
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // A silent key must leave the main signal bit-exact, even when the main
    // signal itself is loud enough to trigger every band.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (processor.isUsingSidechain(), "a wired sidechain drives the detector");
        check (buffersMatch (buffer, reference),
               "a silent key leaves the main signal bit-exact");
        check (processor.getBandReductionDb (0) <= 0.0f,
               "a silent key reports no reduction");
    }

    //==========================================================================
    // A key below the threshold must not carve anything either.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "a key below the threshold is ignored completely");
    }

    //==========================================================================
    // The headline behaviour: a loud key in the low band pulls the low band of
    // the main signal down by exactly the depth.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change + 12.0) < 0.6,
               "a key at the band frequency carves the band by the depth");

        const auto reduction = processor.getBandReductionDb (0);

        check (reduction > 10.0f && reduction < 13.0f,
               "the meter reports the depth that was applied");
        check (processor.getBandReductionDb (3) <= 0.0f,
               "a band that never triggered reports nothing");
    }

    //==========================================================================
    // Depth is a cap, not a ratio: a very loud key cannot carve deeper than the
    // depth control allows.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        setParameterValue (processor, ParamIDs::bandDepth[0], 6.0f);
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change + 6.0) < 0.5, "depth caps the carve instead of scaling it");
    }

    //==========================================================================
    // Band selectivity: a key at 120 Hz must not touch a 6 kHz main signal,
    // even with the high band armed at full depth.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        setParameterValue (processor, ParamIDs::bandFrequency[3], (float) highBandFrequency);
        setParameterValue (processor, ParamIDs::bandDepth[3], 12.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (highBandFrequency, 0.5f, lowBandFrequency, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change) < 0.3, "a low-frequency key leaves the high band alone");
        check (processor.getBandReductionDb (3) <= 0.0f,
               "the untouched high band reports no reduction");
    }

    //==========================================================================
    // Mix, output trim and both bypass paths.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 % mix is a bit-exact pass-through");
    }

    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change - 6.0) < 0.1, "the output trim is applied after carving");
    }

    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter is a bit-exact pass-through");
    }

    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.5f);
        const auto reference = buffer;

        // The crossfade towards the dry signal needs 20 ms, so the second pass
        // is the one that has to be exact.
        auto warmup = buffer;
        processAll (processor, warmup, true);

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference),
               "the host bypass path settles to a bit-exact pass-through");
    }

    //==========================================================================
    // Without a wired sidechain the main input is the key. The detector reads
    // the dry input, so the carve cannot feed back on itself.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepare (processor);

        auto buffer = makeSine (lowBandFrequency, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (! processor.isUsingSidechain(), "an unwired sidechain falls back to the main input");

        const auto change = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (change + 12.0) < 0.6,
               "the fallback detector carves the main input by the depth");
    }

    //==========================================================================
    // Stereo link: a key that only exists on one side must move both output
    // channels by the same amount.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (lowBandFrequency, 0.5f, lowBandFrequency, 0.5f);
        const auto reference = buffer;

        // Silence the right-hand key channel: only the left one is hot.
        buffer.clear (3, 0, buffer.getNumSamples());

        processAll (processor, buffer);

        const auto left = tailRmsDb (buffer, 0);
        const auto right = tailRmsDb (buffer, 1);
        const auto change = left - tailRmsDb (reference, 0);

        check (std::abs (change + 12.0) < 0.6, "a one-sided key still carves");
        check (std::abs (left - right) < 0.05, "both channels get the same carve");
    }

    //==========================================================================
    // A hot, broadband input must stay finite and bounded.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);

        for (int band = 0; band < ParamIDs::numBands; ++band)
            setParameterValue (processor, ParamIDs::bandDepth[band], 24.0f);

        setParameterValue (processor, ParamIDs::threshold, -50.0f);
        prepareWithSidechain (processor);

        auto buffer = makeKeyedBuffer (200.0, 0.9f, 200.0, 0.9f, 0.5);

        waives::dsp::Noise noise;
        noise.seed (12345u);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = 0.9f * noise.next();
        }

        processAll (processor, buffer);

        check (allSamplesFinite (buffer), "broadband full-depth carving stays finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 4.0f,
               "full-depth carving does not blow up");
    }

    //==========================================================================
    // Latency and bus layout.
    {
        MyFirstCarveEQAudioProcessor processor;
        setCarveDefaults (processor);
        prepareWithSidechain (processor);

        check (processor.getLatencySamples() == 0, "carving adds no latency");

        const auto makeFull = [] (const juce::AudioChannelSet& main, const juce::AudioChannelSet& key)
        {
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add (main);
            layout.inputBuses.add (key);
            layout.outputBuses.add (main);
            return layout;
        };

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "a mono main bus with a mono sidechain is supported");

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "a stereo main bus with a stereo sidechain is supported");

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled())),
               "a disabled sidechain is supported");

        check (! processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::create5point1())),
               "a 5.1 sidechain is rejected");

        juce::AudioProcessor::BusesLayout mismatched;
        mismatched.inputBuses.add (juce::AudioChannelSet::stereo());
        mismatched.outputBuses.add (juce::AudioChannelSet::mono());

        check (! processor.isBusesLayoutSupported (mismatched),
               "a stereo input with a mono output is rejected");
    }

    //==========================================================================
    // Display strings have to survive value -> text -> value -> text.
    {
        MyFirstCarveEQAudioProcessor processor;

        const char* ids[] = { ParamIDs::bandFrequency[0], ParamIDs::bandDepth[0],
                              ParamIDs::threshold, ParamIDs::attack, ParamIDs::release,
                              ParamIDs::mix, ParamIDs::output };

        for (const auto* id : ids)
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto normalised : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const auto text = parameter->getText (normalised, 32);
                const auto parsed = parameter->getValueForText (text);
                const auto roundTrip = parameter->getText (parsed, 32);

                check (text == roundTrip,
                       (juce::String (id) + " formats and parses back to the same text")
                           .toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstCarveEQAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bandDepth[0], 7.5f);
        setParameterValue (processor, ParamIDs::bandFrequency[2], 3000.0f);
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::mix, 55.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCarveEQAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto readBack = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (readBack (ParamIDs::bandDepth[0]) - 7.5f) < 0.1f,
               "the low band depth survives a state round-trip");
        check (std::abs (readBack (ParamIDs::bandFrequency[2]) - 3000.0f) < 5.0f,
               "the high-mid band frequency survives a state round-trip");
        check (std::abs (readBack (ParamIDs::threshold) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (readBack (ParamIDs::mix) - 55.0f) < 0.6f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstCarveEQAudioProcessor editorProcessor;
        setCarveDefaults (editorProcessor);
        prepare (editorProcessor);

        std::unique_ptr<MyFirstCarveEQAudioProcessorEditor> editor (
            static_cast<MyFirstCarveEQAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (760, 500);

            auto* lowFrequency = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lowFreqSlider"));
            auto* lowDepth = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lowDepthSlider"));
            auto* highDepth = dynamic_cast<juce::Slider*> (editor->findChildWithID ("highDepthSlider"));
            auto* threshold = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (lowFrequency != nullptr && lowDepth != nullptr && highDepth != nullptr
                       && threshold != nullptr && mixSlider != nullptr,
                   "every band and the global row have their knobs");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 760
                       && constrainer->getMinimumHeight() == 500,
                   "760x500 is the smallest size the layout allows");

            if (lowFrequency != nullptr && lowDepth != nullptr && threshold != nullptr
                && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::bandFrequency[0], 150.0f);
                setParameterValue (editorProcessor, ParamIDs::bandDepth[0], 9.5f);
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::mix, 60.0f);

                check (std::abs (lowFrequency->getValue() - 150.0) < 0.5,
                       "the low band frequency reaches its knob");
                check (std::abs (lowDepth->getValue() - 9.5) < 0.01,
                       "the low band depth reaches its knob");
                check (std::abs (threshold->getValue() + 27.5) < 0.01,
                       "the threshold reaches its knob");
                check (std::abs (mixSlider->getValue() - 60.0) < 0.01,
                       "the mix reaches its knob");

                check (! lowFrequency->getBounds().intersects (lowDepth->getBounds()),
                       "the frequency and depth knobs do not overlap");
                check (! threshold->getBounds().intersects (mixSlider->getBounds()),
                       "the global knobs do not overlap");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
