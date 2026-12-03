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

    void setParameterValue (MyFirstNoiseGateAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstNoiseGateAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstNoiseGateAudioProcessor& processor,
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

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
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

    // A short loud burst followed by a steady quiet tone: the gate has to open
    // on the burst and then decide for itself when to close again.
    juce::AudioBuffer<float> makeBurstThenTone (double burstSeconds, double totalSeconds,
                                                float toneAmplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * totalSeconds));
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (toneAmplitude);

        const auto burstSamples = (int) (sampleRate * burstSeconds);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * 440.0 / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < burstSamples; ++i)
                buffer.setSample (channel, i, 0.5f * (float) std::sin (increment * i));

        return buffer;
    }

    void configureGate (MyFirstNoiseGateAudioProcessor& processor,
                        float thresholdDb,
                        float hysteresisDb,
                        float holdMs,
                        float rangeDb)
    {
        setParameterValue (processor, ParamIDs::threshold, thresholdDb);
        setParameterValue (processor, ParamIDs::hysteresis, hysteresisDb);
        setParameterValue (processor, ParamIDs::hold, holdMs);
        setParameterValue (processor, ParamIDs::range, rangeDb);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 5.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // A signal above the threshold opens the gate, so the output is the input.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -60.0f, 3.0f, 0.0f, -60.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "an open gate passes the signal through unchanged");
    }

    //==========================================================================
    // With the signal below the threshold the gate stays closed and applies
    // the range attenuation.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, -60.0f);

        auto buffer = makeSine (440.0, 1.0, 0.001f);   // -60 dBFS, well below -20
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 55.0, "a closed gate attenuates by the range");
    }

    //==========================================================================
    // Range 0 dB is an identity: the gate closes but lets everything through.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, 0.0f);

        auto buffer = makeSine (440.0, 0.5, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "range 0 dB passes the signal through");
    }

    //==========================================================================
    // Hysteresis keeps the gate open for a level that is below the threshold
    // but still inside the hysteresis band.
    {
        MyFirstNoiseGateAudioProcessor wide;
        MyFirstNoiseGateAudioProcessor none;

        prepare (wide);
        prepare (none);

        configureGate (wide, -20.0f, 12.0f, 0.0f, -40.0f);   // closes below -32 dBFS
        configureGate (none, -20.0f, 0.0f, 0.0f, -40.0f);    // closes below -20 dBFS

        auto reference = makeBurstThenTone (0.1, 1.0, 0.05f);   // burst, then -26 dBFS

        auto wideBuffer = reference;
        auto noneBuffer = reference;

        processAll (wide, wideBuffer);
        processAll (none, noneBuffer);

        const auto wideGainDb = tailRmsDb (wideBuffer, 0) - tailRmsDb (reference, 0);
        const auto noneGainDb = tailRmsDb (noneBuffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (wideGainDb) < 0.5, "hysteresis keeps the gate open inside the band");
        check (noneGainDb < -30.0, "without hysteresis the gate closes below the threshold");
    }

    //==========================================================================
    // Hold keeps the gate open for the set time after the signal stops.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -30.0f, 3.0f, 200.0f, -60.0f);

        auto buffer = makeBurstThenTone (0.1, 0.8, 0.003f);   // burst, then -50 dBFS
        const auto reference = buffer;

        processAll (processor, buffer);

        // 50..150 ms after the burst: still inside the 200 ms hold.
        const auto holdStart = (int) (sampleRate * 0.15);
        const auto holdLength = (int) (sampleRate * 0.1);
        const auto heldGainDb = rmsDb (buffer, 0, holdStart, holdLength)
                                - rmsDb (reference, 0, holdStart, holdLength);

        // 400..700 ms: hold and release are over, the gate is closed.
        const auto closedStart = (int) (sampleRate * 0.4);
        const auto closedLength = (int) (sampleRate * 0.3);
        const auto closedGainDb = rmsDb (buffer, 0, closedStart, closedLength)
                                  - rmsDb (reference, 0, closedStart, closedLength);

        check (heldGainDb > -0.5, "hold keeps the gate open after the signal stops");
        check (closedGainDb < -45.0, "the gate closes once hold and release have passed");
    }

    //==========================================================================
    // A fast attack opens the gate sooner than a slow one.
    {
        MyFirstNoiseGateAudioProcessor fast;
        MyFirstNoiseGateAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        configureGate (fast, -30.0f, 0.0f, 0.0f, -60.0f);
        configureGate (slow, -30.0f, 0.0f, 0.0f, -60.0f);

        setParameterValue (fast, ParamIDs::attack, 0.1f);
        setParameterValue (slow, ParamIDs::attack, 100.0f);

        // Let the gate close on silence first, otherwise it starts open and the
        // attack time has nothing to do.
        auto fastSilence = juce::AudioBuffer<float> (2, (int) (sampleRate * 0.2));
        fastSilence.clear();
        auto slowSilence = fastSilence;

        processAll (fast, fastSilence);
        processAll (slow, slowSilence);

        auto fastBuffer = makeSine (440.0, 0.005, 1.0f);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        const auto fastDb = rmsDb (fastBuffer, 0, 0, fastBuffer.getNumSamples());
        const auto slowDb = rmsDb (slowBuffer, 0, 0, slowBuffer.getNumSamples());

        check (fastDb > slowDb + 3.0, "a fast attack opens the gate sooner than a slow one");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the gate is closed.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, -60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (440.0, 0.1, 0.001f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, -60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (440.0, 0.1, 0.001f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, -60.0f);

        auto buffer = makeSine (440.0, 0.5, 0.001f);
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
    // The attenuation meter holds the peak until it is read, then resets.
    {
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);
        configureGate (processor, -20.0f, 3.0f, 0.0f, -60.0f);

        auto buffer = makeSine (440.0, 0.5, 0.001f);
        processAll (processor, buffer);

        const auto peak = processor.getAttenuationDb();

        check (peak > 50.0f, "the meter reports the attenuation");
        check (std::abs (processor.getAttenuationDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstNoiseGateAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::hold, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.1f, 9.96f, 99.96f, 199.94f, 499.99f, 1999.9f })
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
        MyFirstNoiseGateAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::hold, 120.0f);
        setParameterValue (processor, ParamIDs::range, -24.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstNoiseGateAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* hold = restored.getValueTreeState().getParameter (ParamIDs::hold);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (hold->convertFrom0to1 (hold->getValue()) - 120.0f) < 0.1f,
               "the hold survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstNoiseGateAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstNoiseGateAudioProcessorEditor> editor (
            static_cast<MyFirstNoiseGateAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (760, 460);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* rangeSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rangeSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && rangeSlider != nullptr && mixSlider != nullptr,
                   "the threshold, range and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 760
                       && constrainer->getMinimumHeight() == 460,
                   "760x460 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && rangeSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::range, -18.5f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (rangeSlider->getValue() + 18.5) < 0.01,
                       "the range parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (rangeSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
