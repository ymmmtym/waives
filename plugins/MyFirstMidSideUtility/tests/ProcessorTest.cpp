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

    void setParameterValue (MyFirstMidSideUtilityAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideUtilityAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMidSideUtilityAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeStereo (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.4f);
        return buffer;
    }

    // Left and right differ so mid/side processing is observable.
    juce::AudioBuffer<float> makeWideStereo (double seconds)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * 440.0 / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            buffer.setSample (0, i, 0.4f * (float) std::sin (increment * i));
            buffer.setSample (1, i, 0.3f * (float) std::sin (increment * i + 0.9));
        }

        return buffer;
    }

    // Pure side content: the two channels are exact opposites.
    juce::AudioBuffer<float> makeSideOnly (double seconds)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * 440.0 / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            const auto value = 0.4f * (float) std::sin (increment * i);
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, -value);
        }

        return buffer;
    }

    float maximumChannelDifference (const juce::AudioBuffer<float>& buffer)
    {
        float maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum,
                                  std::abs (buffer.getSample (0, i)
                                            - buffer.getSample (1, i)));

        return maximum;
    }

    float maximumChannelSum (const juce::AudioBuffer<float>& buffer)
    {
        float maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum,
                                  std::abs (buffer.getSample (0, i)
                                            + buffer.getSample (1, i)));

        return maximum;
    }

    double rms (const juce::AudioBuffer<float>& buffer)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = (double) buffer.getSample (channel, i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (buffer.getNumSamples() * buffer.getNumChannels()));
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
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Unity mid, unity side and no solo is an exact L/R round trip.
        MyFirstMidSideUtilityAudioProcessor processor;
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "0 dB mid and side pass the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mid, 6.0f);
        setParameterValue (processor, ParamIDs::side, 12.0f);
        setParameterValue (processor, ParamIDs::solo, 2.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever the gains say");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mid, 6.0f);
        prepare (processor);

        // Identical channels contain no side signal, so a mid boost is a plain
        // 6 dB gain on the whole buffer.
        auto buffer = makeStereo (0.200);
        auto reference = buffer;
        reference.applyGain (juce::Decibels::decibelsToGain (6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "a +6 dB mid boost lifts a centred signal by 6 dB");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::side, 6.0f);
        prepare (processor);

        auto buffer = makeSideOnly (0.200);
        auto reference = buffer;
        reference.applyGain (juce::Decibels::decibelsToGain (6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "a +6 dB side boost lifts a pure side signal by 6 dB");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        auto reference = buffer;
        reference.applyGain (juce::Decibels::decibelsToGain (-6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "the output gain trims the folded L/R signal");
    }

    //--------------------------------------------------------------------------
    {
        // Solo mid is the mono fold: both channels carry the same signal.
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::solo, 1.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        processAll (processor, buffer);

        check (maximumChannelDifference (buffer) < 1.0e-7f,
               "solo mid collapses the output to mono");
        check (isFinite (buffer), "solo mid stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // Solo mid must ignore the side gain, otherwise the mono check lies.
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::solo, 1.0f);
        setParameterValue (processor, ParamIDs::side, 24.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        processAll (processor, buffer);

        check (maximumChannelDifference (buffer) < 1.0e-7f,
               "solo mid stays mono even with a large side boost");
    }

    //--------------------------------------------------------------------------
    {
        // Solo side leaves only the anti-phase component.
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::solo, 2.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        processAll (processor, buffer);

        check (maximumChannelSum (buffer) < 1.0e-7f,
               "solo side leaves left and right exactly anti-phase");
        check (rms (buffer) > 0.01, "solo side still passes the side signal");
    }

    //--------------------------------------------------------------------------
    {
        // -60 dB is the practical "remove the side" setting.
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::side, -60.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.200);
        processAll (processor, buffer);

        check (maximumChannelDifference (buffer) < 2.0e-3f,
               "side at -60 dB collapses the image to near mono");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeWideStereo (0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mid, 12.0f);
        setParameterValue (processor, ParamIDs::solo, 2.0f);
        prepare (processor);

        // The wet mix starts at unity; let the host-bypass fade reach dry.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeWideStereo (0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && silence.getMagnitude (0, silence.getNumSamples()) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // A mono stream has no side signal, so the mid gain is a plain trim.
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mid, 6.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, blockSize * 4);
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.4f);

        auto reference = buffer;
        reference.applyGain (juce::Decibels::decibelsToGain (6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "mono input is trimmed by the mid gain without crashing");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator round-trips every parameter through value -> text ->
    // value -> text, so the signed dB labels have to parse back.
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        auto* mid = processor.getValueTreeState().getParameter (ParamIDs::mid);

        for (const auto value : { -24.0f, -6.0f, 0.0f, 6.0f, 24.0f })
        {
            const auto first = mid->getText (mid->convertTo0to1 (value), 32);
            const auto back = mid->convertFrom0to1 (mid->getValueForText (first));
            const auto second = mid->getText (mid->convertTo0to1 (back), 32);

            check (first == second, "mid dB text settles through a value round-trip");
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMidSideUtilityAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mid, 3.5f);
        setParameterValue (processor, ParamIDs::side, -7.5f);
        setParameterValue (processor, ParamIDs::solo, 2.0f);
        setParameterValue (processor, ParamIDs::output, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMidSideUtilityAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* mid  = restored.getValueTreeState().getParameter (ParamIDs::mid);
        auto* side = restored.getValueTreeState().getParameter (ParamIDs::side);
        auto* solo = restored.getValueTreeState().getParameter (ParamIDs::solo);

        check (std::abs (mid->convertFrom0to1 (mid->getValue()) - 3.5f) < 0.05f
                   && std::abs (side->convertFrom0to1 (side->getValue()) + 7.5f) < 0.05f
                   && std::abs (solo->convertFrom0to1 (solo->getValue()) - 2.0f) < 0.01f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
