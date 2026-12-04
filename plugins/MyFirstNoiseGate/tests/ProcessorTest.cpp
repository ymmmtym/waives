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
        buffer.applyGain (amplitude);
        return buffer;
    }

    // A loud burst followed by a quieter tone, so the gate has something to
    // open on and something to close on.
    juce::AudioBuffer<float> makeBurstThenQuiet (double seconds, double burstSeconds,
                                                 float burstAmplitude, float quietAmplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, 440.0, sampleRate);

        const auto burstSamples = juce::jlimit (0, buffer.getNumSamples(),
                                                (int) (sampleRate * burstSeconds));
        buffer.applyGain (0, burstSamples, burstAmplitude);
        buffer.applyGain (burstSamples, buffer.getNumSamples() - burstSamples, quietAmplitude);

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

    // How much quieter the processed signal is than the input, over a region.
    double attenuationDb (const juce::AudioBuffer<float>& reference,
                          const juce::AudioBuffer<float>& processed,
                          int channel, int start, int length)
    {
        return rmsDb (reference, channel, start, length) - rmsDb (processed, channel, start, length);
    }

    double tailAttenuationDb (const juce::AudioBuffer<float>& reference,
                              const juce::AudioBuffer<float>& processed,
                              int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        return attenuationDb (reference, processed, channel, start,
                              reference.getNumSamples() - start);
    }
}

int main()
{
    //==========================================================================
    // A signal above the threshold must come through untouched.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 6.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);
        setParameterValue (processor, ParamIDs::detectHpf, 20.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = tailAttenuationDb (reference, buffer, 0);

        check (std::abs (gain) < 0.01, "an open gate passes the signal at unity gain");
        check (processor.isGateOpen(), "the gate reports that it is open");
    }

    //==========================================================================
    // A signal below the threshold is attenuated by exactly the floor.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 6.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);
        setParameterValue (processor, ParamIDs::release, 10.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);
        setParameterValue (processor, ParamIDs::detectHpf, 20.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 0.01f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto attenuation = tailAttenuationDb (reference, buffer, 0);

        check (attenuation > 59.0 && attenuation < 61.0,
               "a closed gate attenuates by the floor (-60 dB)");
        check (! processor.isGateOpen(), "the gate reports that it is closed");
    }

    //==========================================================================
    // Floor 0 dB means the gate attenuates nothing, and that must be exact.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::floorDb, 0.0f);
        setParameterValue (processor, ParamIDs::release, 10.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.01f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "floor 0 dB passes a closed gate through unchanged");
    }

    //==========================================================================
    // Hysteresis: a signal that sits between the close threshold and the
    // threshold keeps the gate open, and without it the same signal closes.
    {
        const auto process = [] (float hysteresis)
        {
            MyFirstNoiseGateAudioProcessor processor;
            setParameterValue (processor, ParamIDs::threshold, -20.0f);
            setParameterValue (processor, ParamIDs::hysteresis, hysteresis);
            setParameterValue (processor, ParamIDs::attack, 0.1f);
            setParameterValue (processor, ParamIDs::hold, 0.0f);
            setParameterValue (processor, ParamIDs::release, 20.0f);
            setParameterValue (processor, ParamIDs::floorDb, -60.0f);
            setParameterValue (processor, ParamIDs::detectHpf, 20.0f);

            prepare (processor);

            auto buffer = makeBurstThenQuiet (0.7, 0.1, 0.5f, 0.05f);
            const auto reference = buffer;

            processAll (processor, buffer);

            const auto start = buffer.getNumSamples() - (int) (0.1 * sampleRate);
            return attenuationDb (reference, buffer, 0, start,
                                  buffer.getNumSamples() - start);
        };

        const auto withHysteresis = process (12.0f);
        const auto withoutHysteresis = process (0.0f);

        check (std::abs (withHysteresis) < 0.5,
               "hysteresis keeps the gate open inside the band");
        check (withoutHysteresis > 40.0,
               "without hysteresis the same level closes the gate");
    }

    //==========================================================================
    // Hold keeps the gate open for the configured time after the signal falls.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::hold, 200.0f);
        setParameterValue (processor, ParamIDs::release, 5.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);
        setParameterValue (processor, ParamIDs::detectHpf, 20.0f);

        prepare (processor);

        auto buffer = makeBurstThenQuiet (0.7, 0.05, 0.5f, 0.05f);
        const auto reference = buffer;

        processAll (processor, buffer);

        // 50..100 ms after the burst: still inside the 200 ms hold.
        const auto burstSamples = (int) (0.05 * sampleRate);
        const auto earlyStart = burstSamples + (int) (0.05 * sampleRate);
        const auto earlyLength = (int) (0.05 * sampleRate);
        const auto early = attenuationDb (reference, buffer, 0, earlyStart, earlyLength);

        const auto lateStart = buffer.getNumSamples() - (int) (0.1 * sampleRate);
        const auto late = attenuationDb (reference, buffer, 0, lateStart,
                                         buffer.getNumSamples() - lateStart);

        check (std::abs (early) < 0.5, "hold keeps the gate open after the signal falls");
        check (late > 40.0, "the gate closes once the hold time has passed");
    }

    //==========================================================================
    // Stereo link: a loud left channel opens the gate for a quiet right one.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);
        setParameterValue (processor, ParamIDs::detectHpf, 20.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 0.5f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.01f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto left  = attenuationDb (reference, buffer, 0, start, length);
        const auto right = attenuationDb (reference, buffer, 1, start, length);

        check (std::abs (left) < 0.01, "the loud channel is passed at unity");
        check (std::abs (right) < 0.01, "the linked quiet channel is opened too");
    }

    //==========================================================================
    // Both bypass routes pass a quiet signal through untouched.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.01f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (440.0, 0.5, 0.01f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // The attenuation meter holds its peak until it is read.
    {
        MyFirstNoiseGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::floorDb, -60.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.2, 0.01f);
        processAll (processor, buffer);

        const auto first = processor.getAttenuationDb();
        const auto second = processor.getAttenuationDb();

        check (first > 40.0f, "the meter reports the attenuation");
        check (second < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstNoiseGateAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::hold, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.1f, 99.96f, 150.0f, 999.94f, 999.99f, 1000.0f })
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
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 9.0f);
        setParameterValue (processor, ParamIDs::hold, 120.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstNoiseGateAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* hysteresis = restored.getValueTreeState().getParameter (ParamIDs::hysteresis);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (hysteresis->convertFrom0to1 (hysteresis->getValue()) - 9.0f) < 0.1f,
               "the hysteresis survives a state round-trip");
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
            editor->setSize (700, 420);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* holdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("holdSlider"));
            auto* floorSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("floorSlider"));

            check (thresholdSlider != nullptr && holdSlider != nullptr && floorSlider != nullptr,
                   "the threshold, hold and floor knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 420,
                   "700x420 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && holdSlider != nullptr && floorSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::hold, 75.0f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (holdSlider->getValue() - 75.0) < 0.01,
                       "the hold parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (holdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
