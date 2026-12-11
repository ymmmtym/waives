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
    constexpr int latency = MyFirstSpectralGateAudioProcessor::latencySamples;

    void setParameterValue (MyFirstSpectralGateAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpectralGateAudioProcessor& processor,
                  int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpectralGateAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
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

    double attenuationDb (const juce::AudioBuffer<float>& reference,
                          const juce::AudioBuffer<float>& processed,
                          int channel, int start, int length)
    {
        return rmsDb (reference, channel, start, length) - rmsDb (processed, channel, start, length);
    }

    /** True when `processed` is exactly `reference` delayed by the reported
        latency, with silence in front. */
    bool matchesDelayed (const juce::AudioBuffer<float>& reference,
                         const juce::AudioBuffer<float>& processed,
                         int delaySamples, int from = 0)
    {
        if (reference.getNumChannels() != processed.getNumChannels()
            || reference.getNumSamples() != processed.getNumSamples())
            return false;

        for (int channel = 0; channel < reference.getNumChannels(); ++channel)
        {
            if (from == 0)
                for (int i = 0; i < delaySamples && i < processed.getNumSamples(); ++i)
                    if (std::abs (processed.getSample (channel, i)) > 1.0e-9f)
                        return false;

            for (int i = juce::jmax (delaySamples, from); i < reference.getNumSamples(); ++i)
            {
                const auto expected = reference.getSample (channel, i - delaySamples);
                const auto actual = processed.getSample (channel, i);

                if (! std::isfinite (actual) || std::abs (actual - expected) > 1.0e-9f)
                    return false;
            }
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // Reduction 0 dB applies a gain of exactly 1 to every bin, so the only
    // thing left is the transform itself: the output must be the input delayed
    // by the reported latency, at the same level.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::reduction, 0.0f);
        setParameterValue (processor, ParamIDs::release, 120.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        bool levelOk = true;
        bool waveformOk = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto start = buffer.getNumSamples() / 2;
            const auto length = buffer.getNumSamples() - start;

            if (std::abs (attenuationDb (reference, buffer, channel, start, length)) > 0.1)
                levelOk = false;

            // Compare the steady-state waveform, shifted by the latency.
            for (int i = start; i < buffer.getNumSamples(); ++i)
            {
                const auto expected = reference.getSample (channel, i - latency);

                if (std::abs (buffer.getSample (channel, i) - expected) > 1.0e-5f)
                    waveformOk = false;
            }
        }

        check (processor.getLatencySamples() == latency,
               "the reported latency is fftSize - 1");
        check (levelOk, "reduction 0 dB leaves the level untouched");
        check (waveformOk, "reduction 0 dB is a latency-compensated pass-through");
    }

    //==========================================================================
    // A loud tone sits above the threshold and has to come through at unity.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -70.0f);
        setParameterValue (processor, ParamIDs::reduction, 48.0f);
        setParameterValue (processor, ParamIDs::release, 120.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (attenuationDb (reference, buffer, 0, start, length)) < 0.5,
               "a tone above the threshold passes at unity gain");
        check (std::abs (attenuationDb (reference, buffer, 1, start, length)) < 0.5,
               "both channels pass the tone at unity gain");
    }

    //==========================================================================
    // A tone far below the threshold is attenuated by the reduction depth.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::reduction, 40.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.001f);   // -60 dBFS
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto attenuation = attenuationDb (reference, buffer, 0, start, length);

        check (attenuation > 35.0 && attenuation < 45.0,
               "a quiet tone is attenuated by the reduction depth (40 dB)");
        check (processor.getReductionDb() > 30.0f,
               "the reduction meter reports the deepest attenuation");
        check (processor.getReductionDb() < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Mix 0 % has to be a bit-exact delayed copy of the input, which is what
    // makes the control usable for parallel processing.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::reduction, 60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (matchesDelayed (reference, buffer, latency),
               "mix 0 % is a bit-exact delayed copy of the input");
    }

    //==========================================================================
    // Both bypass routes pass the signal through with the same latency.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::reduction, 60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (matchesDelayed (reference, buffer, latency),
               "the bypass parameter passes the signal through at the same latency");

        // A fresh instance, because the dry line still holds the previous run.
        MyFirstSpectralGateAudioProcessor hostProcessor;
        setParameterValue (hostProcessor, ParamIDs::threshold, -20.0f);
        setParameterValue (hostProcessor, ParamIDs::reduction, 60.0f);
        setParameterValue (hostProcessor, ParamIDs::bypass, 0.0f);

        prepare (hostProcessor);

        auto hostBuffer = makeSine (997.0, 1.0, 0.5f);
        const auto hostReference = hostBuffer;

        processAll (hostProcessor, hostBuffer, true);

        // The host bypass crossfades to the dry signal over 20 ms, like the
        // bypass parameter, so compare after the ramp.
        check (matchesDelayed (hostReference, hostBuffer, latency, (int) (0.1 * sampleRate)),
               "the host bypass passes the signal through at the same latency");
    }

    //==========================================================================
    // Mono has to work with the same latency and without NaNs.
    {
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -70.0f);
        setParameterValue (processor, ParamIDs::reduction, 48.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, 1);

        auto buffer = makeSine (997.0, 0.5, 0.5f, 1);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (attenuationDb (reference, buffer, 0, start, length)) < 0.5,
               "a mono signal passes at unity gain");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstSpectralGateAudioProcessor processor;

        for (const auto* id : { ParamIDs::threshold, ParamIDs::reduction,
                                ParamIDs::release, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.1f, 9.96f, 99.94f, 150.0f, 999.94f, 999.99f, 1000.0f })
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
        MyFirstSpectralGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::reduction, 18.0f);
        setParameterValue (processor, ParamIDs::mix, 60.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstSpectralGateAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* reduction = restored.getValueTreeState().getParameter (ParamIDs::reduction);
        auto* mix = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (reduction->convertFrom0to1 (reduction->getValue()) - 18.0f) < 0.1f,
               "the reduction survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 60.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstSpectralGateAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstSpectralGateAudioProcessorEditor> editor (
            static_cast<MyFirstSpectralGateAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 340);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* reductionSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("reductionSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && reductionSlider != nullptr && mixSlider != nullptr,
                   "the threshold, reduction and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 340,
                   "560x340 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && reductionSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::mix, 42.0f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 42.0) < 0.01,
                       "the mix parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (reductionSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
