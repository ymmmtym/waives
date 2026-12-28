// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstSaturatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSaturatorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSaturatorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int lengthSamples)
    {
        juce::AudioBuffer<float> buffer (2, lengthSamples);
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    // The wet path is delayed by the 2x resampler, and the dry path is delayed
    // by the same amount, so a pass-through is the input shifted by latency.
    bool buffersMatchDelayed (const juce::AudioBuffer<float>& actual,
                              const juce::AudioBuffer<float>& reference,
                              int latency,
                              float tolerance = 1.0e-6f)
    {
        if (actual.getNumChannels() != reference.getNumChannels()
            || actual.getNumSamples() != reference.getNumSamples())
            return false;

        for (int channel = 0; channel < actual.getNumChannels(); ++channel)
        {
            for (int i = 0; i < actual.getNumSamples(); ++i)
            {
                const auto expected = i >= latency ? reference.getSample (channel, i - latency)
                                                   : 0.0f;
                const auto value = actual.getSample (channel, i);

                if (! std::isfinite (value) || std::abs (value - expected) > tolerance)
                    return false;
            }
        }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (length * buffer.getNumChannels()));
    }

    double rmsAfterLatency (const juce::AudioBuffer<float>& buffer, int latency)
    {
        const auto length = buffer.getNumSamples() - latency;
        return length > 0 ? rms (buffer, latency, length) : 0.0;
    }

    float mean (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
                sum += (double) buffer.getSample (channel, start + i);

        return (float) (sum / (double) (length * buffer.getNumChannels()));
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Mix is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        const auto latency = processor.getLatencySamples();
        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, latency),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        const auto latency = processor.getLatencySamples();
        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, latency),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        const auto latency = processor.getLatencySamples();
        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, latency),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        const auto latency = processor.getLatencySamples();
        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatchDelayed (buffer, reference, latency),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // With no wet signal the output is the dry path, so an impulse lands at
        // exactly the reported latency.
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (4000);
        processAll (processor, buffer);

        int peakIndex = 0;
        float peak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto magnitude = std::abs (buffer.getSample (0, i));

            if (magnitude > peak)
            {
                peak = magnitude;
                peakIndex = i;
            }
        }

        check (peakIndex == processor.getLatencySamples(),
               "the dry path is delayed by exactly the reported latency");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 30.0f);
        setParameterValue (processor, ParamIDs::character, 0.0f);   // Soft
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200, 0.9f);
        processAll (processor, buffer);

        const auto peak = peakMagnitude (buffer);

        check (isFinite (buffer) && peak < 1.5f,
               "soft saturation keeps a hot sine near tanh's +/-1 ceiling");
        check (peak > 0.5f, "soft saturation still passes a hot sine at full level");
    }

    //--------------------------------------------------------------------------
    {
        for (const auto character : { 1.0f, 2.0f })   // Tape, Tube
        {
            MyFirstSaturatorAudioProcessor processor;
            setParameterValue (processor, ParamIDs::drive, 36.0f);
            setParameterValue (processor, ParamIDs::character, character);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            prepare (processor);

            auto buffer = makeSine (1000.0, 0.200, 0.9f);
            processAll (processor, buffer);

            const auto name = character < 1.5f ? "tape" : "tube";
            check (isFinite (buffer) && peakMagnitude (buffer) < 2.0f,
                   (juce::String ("36 dB into the ") + name + " curve stays bounded").toRawUTF8());

            if (character > 1.5f)
            {
                const auto offset = mean (buffer, (int) (sampleRate * 0.100),
                                          (int) (sampleRate * 0.100));
                check (std::abs (offset) < 0.02f,
                       "the tube curve's DC offset is removed by the blocker");
            }
        }
    }

    //--------------------------------------------------------------------------
    {
        // Tone is a tilt: the same wet signal must be brighter or darker.
        const auto toneRms = [] (double frequency, float tone)
        {
            MyFirstSaturatorAudioProcessor processor;
            setParameterValue (processor, ParamIDs::drive, 0.0f);
            setParameterValue (processor, ParamIDs::character, 0.0f);
            setParameterValue (processor, ParamIDs::tone, tone);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            prepare (processor);

            auto buffer = makeSine (frequency, 0.200, 0.5f);
            processAll (processor, buffer);

            return rmsAfterLatency (buffer, processor.getLatencySamples());
        };

        const auto brightHigh = toneRms (8000.0, 100.0f);
        const auto darkHigh = toneRms (8000.0, -100.0f);
        check (brightHigh > darkHigh * 1.5,
               "positive Tone brightens a high-frequency signal");

        const auto brightLow = toneRms (100.0, 100.0f);
        const auto darkLow = toneRms (100.0, -100.0f);
        check (darkLow > brightLow * 1.5,
               "negative Tone darkens by lifting the low band");
    }

    //--------------------------------------------------------------------------
    {
        // Output trims the wet signal, not the dry side.
        const auto wetRms = [] (float outputDb)
        {
            MyFirstSaturatorAudioProcessor processor;
            setParameterValue (processor, ParamIDs::drive, 0.0f);
            setParameterValue (processor, ParamIDs::character, 0.0f);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::output, outputDb);
            prepare (processor);

            auto buffer = makeSine (1000.0, 0.200, 0.3f);
            processAll (processor, buffer);

            return rmsAfterLatency (buffer, processor.getLatencySamples());
        };

        const auto unity = wetRms (0.0f);
        const auto trimmed = wetRms (-6.0f);
        const auto differenceDb = juce::Decibels::gainToDecibels ((float) (trimmed / unity));

        check (std::abs (differenceDb + 6.0f) < 0.1f,
               "output gain trims a fully wet signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // Mono sessions run through the same two-channel resampler.
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        setParameterValue (processor, ParamIDs::character, 2.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.200));
        fillWithSine (buffer, 440.0, sampleRate);

        processAll (processor, buffer);

        check (isFinite (buffer) && peakMagnitude (buffer) > 0.0f,
               "a mono session is processed without reading past the resampler");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::character, 2.0f);
        setParameterValue (processor, ParamIDs::tone, -40.0f);
        setParameterValue (processor, ParamIDs::mix, 60.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstSaturatorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* drive = restored.getValueTreeState().getParameter (ParamIDs::drive);
        auto* character = restored.getValueTreeState().getParameter (ParamIDs::character);
        auto* tone = restored.getValueTreeState().getParameter (ParamIDs::tone);

        check (std::abs (drive->convertFrom0to1 (drive->getValue()) - 24.0f) < 0.05f
                   && std::abs (character->convertFrom0to1 (character->getValue()) - 2.0f) < 0.05f
                   && std::abs (tone->convertFrom0to1 (tone->getValue()) + 40.0f) < 0.5f,
               "session state round-trips through get/setStateInformation");
    }

    //--------------------------------------------------------------------------
    {
        // The CLAP validator feeds every parameter through value -> text -> value
        // -> text, so each unit label has to parse back to the same value.
        MyFirstSaturatorAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };
        const Case cases[] = {
            { ParamIDs::drive,  { 0.0f, 12.0f, 36.0f } },
            { ParamIDs::tone,   { -100.0f, -1.0f, 0.0f, 1.0f, 100.0f } },
            { ParamIDs::mix,    { 0.0f, 50.0f, 100.0f } },
            { ParamIDs::output, { -24.0f, 0.0f, 12.0f } },
        };

        bool settled = true;

        for (const auto& item : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (item.id);

            for (const auto value : item.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (
                    parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                settled = settled && first == second;
            }
        }

        check (settled, "parameter text settles through value -> text -> value -> text");
    }

    return report();
}
