// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstGraphicEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstGraphicEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstGraphicEQAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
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

    // Steady-state gain applied to a sine, measured over the second half so the
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    double measureGainDb (std::size_t band, float bandGainDb, double frequency,
                          double rate = sampleRate)
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bands[band], bandGainDb);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor, rate);

        auto buffer = makeSine (frequency, 0.5, 0.25f, rate);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    constexpr std::size_t band1k = 5;
    constexpr std::size_t band4k = 7;
    constexpr std::size_t band16k = 9;

    //==========================================================================
    // Every band at 0 dB is exactly identity, so the chain is a true
    // pass-through rather than a rounding-level copy.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "flat EQ is a bit-exact pass-through");
    }

    //==========================================================================
    // A single band moves its own centre by the requested amount.
    {
        const auto boost = measureGainDb (band1k, 12.0f, 1000.0);
        const auto cut   = measureGainDb (band1k, -12.0f, 1000.0);

        check (boost > 11.5 && boost < 12.5, "+12 dB on the 1 kHz band lifts 1 kHz by 12 dB");
        check (cut < -11.5 && cut > -12.5, "-12 dB on the 1 kHz band drops 1 kHz by 12 dB");
    }

    //==========================================================================
    // Bands are independent: moving one leaves a distant frequency alone.
    {
        const auto distant = measureGainDb (band1k, 12.0f, 100.0);

        check (std::abs (distant) < 0.2, "the 1 kHz band does not touch 100 Hz");
    }

    //==========================================================================
    // Several bands can move in opposite directions at once.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bands[band1k], 12.0f);
        setParameterValue (processor, ParamIDs::bands[band4k], -12.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor);

        auto lowBuffer = makeSine (1000.0, 0.5, 0.25f);
        const auto lowReference = lowBuffer;
        processAll (processor, lowBuffer);

        auto highBuffer = makeSine (4000.0, 0.5, 0.25f);
        const auto highReference = highBuffer;
        processAll (processor, highBuffer);

        const auto low = gainDb (lowReference, lowBuffer, 0);
        const auto high = gainDb (highReference, highBuffer, 0);

        // The two bells overlap by about 0.5 dB at this Q, so the bounds allow
        // for the neighbour rather than demanding the isolated 12 dB.
        check (low > 11.0 && low < 12.5, "the 1 kHz band still boosts while 4 kHz is cut");
        check (high < -11.0 && high > -12.5, "the 4 kHz band cuts while 1 kHz is boosted");
    }

    //==========================================================================
    // The output trim is independent of the bands.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, 6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 5.9 && gain < 6.1, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bands[band1k], 9.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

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
    // Silence stays silent and finite.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bands[band1k], 12.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstGraphicEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bands[band1k], 12.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 11.5 && gain < 12.5, "mono input is equalised");
    }

    //==========================================================================
    // The bells follow the session sample rate.
    {
        const auto gain = measureGainDb (band1k, 12.0f, 1000.0, 96000.0);

        check (gain > 11.5 && gain < 12.5, "the 1 kHz band is the same at 96 kHz");
    }

    //==========================================================================
    // The top band sits below Nyquist at 48 kHz and still works.
    {
        const auto gain = measureGainDb (band16k, 12.0f, 16000.0);

        check (gain > 11.0 && gain < 12.5, "the 16 kHz band boosts 16 kHz");
    }

    //==========================================================================
    // Session state round-trips through the host's save/restore.
    {
        MyFirstGraphicEQAudioProcessor source;
        setParameterValue (source, ParamIDs::bands[band4k], -7.5f);
        setParameterValue (source, ParamIDs::output, 3.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstGraphicEQAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto bandValue = restored.getValueTreeState()
                                   .getParameter (ParamIDs::bands[band4k])->getValue();
        const auto outputValue = restored.getValueTreeState()
                                     .getParameter (ParamIDs::output)->getValue();

        check (std::abs (bandValue - source.getValueTreeState()
                                       .getParameter (ParamIDs::bands[band4k])->getValue()) < 1.0e-6f,
               "the 4 kHz band survives a state round-trip");
        check (std::abs (outputValue - source.getValueTreeState()
                                         .getParameter (ParamIDs::output)->getValue()) < 1.0e-6f,
               "the output trim survives a state round-trip");
    }

    return report();
}
