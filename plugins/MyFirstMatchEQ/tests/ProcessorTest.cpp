// Headless test driver: drives the real AudioProcessor through processBlock()
// with no host and no audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMatchEQAudioProcessor& processor,
                            const char* parameterID, float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMatchEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstMatchEQAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer, bool hostBypass = false)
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
        buffer.applyGain (amplitude);
        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (0, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    /** Learns a 1 kHz reference 20 dB louder than the source, then measures the
        gain the correction applies to a 1 kHz tone. */
    void learnReferenceOverSource (MyFirstMatchEQAudioProcessor& processor,
                                   float amountPercent)
    {
        setParameterValue (processor, ParamIDs::amount, amountPercent);

        setParameterValue (processor, ParamIDs::learnReference, 1.0f);
        auto reference = makeSine (1000.0, 1.0, 0.5f);
        processAll (processor, reference);
        setParameterValue (processor, ParamIDs::learnReference, 0.0f);

        setParameterValue (processor, ParamIDs::learnSource, 1.0f);
        auto source = makeSine (1000.0, 1.0, 0.05f);
        processAll (processor, source);
        setParameterValue (processor, ParamIDs::learnSource, 0.0f);
    }

    double measureGainDb (float amountPercent, double frequency)
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);

        learnReferenceOverSource (processor, amountPercent);

        auto buffer = makeSine (frequency, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = reference.getNumSamples() / 2;

        return rmsDb (buffer, start, buffer.getNumSamples() - start)
               - rmsDb (reference, start, reference.getNumSamples() - start);
    }
}

int main()
{
    //==========================================================================
    // Nothing learned yet: the correction curve is flat and the plugin is a true
    // pass-through.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "with nothing learned the output is the input");
        check (! processor.hasReference() && ! processor.hasSource(),
               "a fresh instance reports no learned curve");
    }

    //==========================================================================
    // Learning a 1 kHz reference 20 dB above the source boosts 1 kHz by the
    // clamped maximum.
    {
        const auto gain = measureGainDb (100.0f, 1000.0);

        check (gain > 6.0, "the learned band at 1 kHz is boosted");
        check (gain < 13.0, "the correction stays inside the +/-12 dB clamp");
    }

    //==========================================================================
    // A band neither capture contains is left alone.
    {
        const auto gain = measureGainDb (100.0f, 100.0);


        check (std::abs (gain) < 1.5, "a band with no learned content stays at unity");
    }

    //==========================================================================
    // Amount scales the correction, and 0 % is a bit-exact pass-through even
    // after learning.
    {
        const auto full = measureGainDb (100.0f, 1000.0);
        const auto half = measureGainDb (50.0f, 1000.0);

        check (half > 8.0 && half < 11.5 && half < full,
               "50 % applies half of the 20 dB difference (the full curve hits the clamp)");

        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 0.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "amount 0 % is a bit-exact pass-through");
    }

    //==========================================================================
    // The clear parameter forgets both curves.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 100.0f);

        setParameterValue (processor, ParamIDs::clear, 1.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;
        processAll (processor, buffer);

        setParameterValue (processor, ParamIDs::clear, 0.0f);

        check (buffersMatch (buffer, reference), "clear restores the pass-through");
        check (! processor.hasReference() && ! processor.hasSource(),
               "clear drops both learned flags");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // The bypass ramps the wet signal down over 20 ms; settle it first.
        auto warmUp = makeSine (1000.0, 0.1, 0.2f);
        processAll (processor, warmUp);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;
        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.2f);
        const auto hostReference = hostBuffer;
        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() passes the signal through");
    }

    //==========================================================================
    // The output trim is independent of the curve.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.1f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = reference.getNumSamples() / 2;
        const auto gain = rmsDb (buffer, start, buffer.getNumSamples() - start)
                          - rmsDb (reference, start, reference.getNumSamples() - start);

        check (gain > 5.9 && gain < 6.1, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Silence stays silent and finite, and mono is supported.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 100.0f);

        // The bells still hold the learned tone, so let the tail decay in one
        // block before measuring: they are filters, not a gate.
        juce::AudioBuffer<float> settle (2, (int) (sampleRate * 0.2));
        settle.clear();
        processAll (processor, settle);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();
        processAll (processor, silence);

        check (rmsDb (silence, 0, silence.getNumSamples()) <= -120.0,
               "silence in stays silent out");

        MyFirstMatchEQAudioProcessor monoProcessor;
        prepare (monoProcessor, sampleRate, 1);
        learnReferenceOverSource (monoProcessor, 100.0f);

        juce::AudioBuffer<float> mono (1, (int) sampleRate);
        fillWithSine (mono, 1000.0, sampleRate);
        mono.applyGain (0.1f);

        const auto reference = mono;
        processAll (monoProcessor, mono);

        const auto start = reference.getNumSamples() / 2;
        const auto gain = rmsDb (mono, start, mono.getNumSamples() - start)
                          - rmsDb (reference, start, reference.getNumSamples() - start);

        check (gain > 3.0, "a mono instance applies the learned curve");
    }

    //==========================================================================
    // A host that holds Clear at 1.0 clears once, not on every block.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::clear, 1.0f);

        auto buffer = makeSine (1000.0, 0.2, 0.2f);
        processAll (processor, buffer);

        check (! processor.hasReference() && ! processor.hasSource(),
               "clear drops the learned curves");

        setParameterValue (processor, ParamIDs::learnReference, 1.0f);
        auto reference = makeSine (1000.0, 0.5, 0.5f);
        processAll (processor, reference);
        setParameterValue (processor, ParamIDs::learnReference, 0.0f);

        check (processor.hasReference(),
               "learning still works while clear is held, so clear is edge triggered");

        setParameterValue (processor, ParamIDs::clear, 0.0f);
    }

    //==========================================================================
    // Learned curves survive a session round trip.
    {
        MyFirstMatchEQAudioProcessor processor;
        prepare (processor);
        learnReferenceOverSource (processor, 100.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMatchEQAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (restored.hasReference() && restored.hasSource(),
               "the learned flags survive a state round trip");
    }

    return report();
}
