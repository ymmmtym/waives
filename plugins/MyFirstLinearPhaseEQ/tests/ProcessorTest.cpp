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
    constexpr int latency = MyFirstLinearPhaseEQAudioProcessor::latencySamples();

    void setParameterValue (MyFirstLinearPhaseEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLinearPhaseEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstLinearPhaseEQAudioProcessor& processor,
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

    // A sine repeats every sampleRate/frequency samples, so a wrong latency
    // that is a whole number of periods apart still lines up. The identity and
    // bypass checks need a signal without that periodicity.
    juce::AudioBuffer<float> makeNoise (int numSamples, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        waives::dsp::Noise noise;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            noise.seed ((std::uint32_t) (0x1234567u + (std::uint32_t) channel * 7919u));
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
                samples[i] = amplitude * noise.next();
        }

        return buffer;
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
    // STFT start-up and the smoothing do not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    double measureGainDb (double frequency,
                          float lowGain, float lowFreq,
                          float bellGain, float bellFreq, float bellQ,
                          float highGain, float highFreq)
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowGain, lowGain);
        setParameterValue (processor, ParamIDs::lowFreq, lowFreq);
        setParameterValue (processor, ParamIDs::bellGain, bellGain);
        setParameterValue (processor, ParamIDs::bellFreq, bellFreq);
        setParameterValue (processor, ParamIDs::bellQ, bellQ);
        setParameterValue (processor, ParamIDs::highGain, highGain);
        setParameterValue (processor, ParamIDs::highFreq, highFreq);
        prepare (processor);

        auto reference = makeSine (frequency, 1.0, 0.25f);
        auto processed = reference;
        processAll (processor, processed);

        return gainDb (reference, processed, 0);
    }

    // Difference between the processed output and the input delayed by the
    // reported latency, over the second half.
    float delayedDifference (const juce::AudioBuffer<float>& reference,
                             const juce::AudioBuffer<float>& processed, int channel)
    {
        float worst = 0.0f;

        for (int i = reference.getNumSamples() / 2; i < reference.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (processed.getSample (channel, i)
                                                 - reference.getSample (channel, i - latency)));

        return worst;
    }
}

int main()
{
    //==========================================================================
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == latency,
               "the reported latency is the STFT size");
        check (processor.getTailLengthSeconds() > 0.0,
               "the tail length covers the latency");
    }

    // Flat settings must return the input unchanged, only delayed.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        prepare (processor);

        auto reference = makeSine (1000.0, 1.0, 0.25f);
        auto processed = reference;
        processAll (processor, processed);

        const auto difference = delayedDifference (reference, processed, 0);

        check (difference < 1.0e-4f,
               "0 dB on every band reconstructs the delayed input");
        check (delayedDifference (reference, processed, 1) < 1.0e-4f,
               "the right channel reconstructs as well");
    }

    // The bell band boosts its centre and leaves a distant band alone.
    {
        const auto bell = measureGainDb (1000.0, 0.0f, 120.0f, 6.0f, 1000.0f, 1.0f, 0.0f, 8000.0f);
        const auto distant = measureGainDb (8000.0, 0.0f, 120.0f, 6.0f, 1000.0f, 1.0f, 0.0f, 8000.0f);

        check (std::abs (bell - 6.0) < 1.0,
               "a +6 dB bell at 1 kHz boosts a 1 kHz sine by 6 dB");
        check (std::abs (distant) < 0.5,
               "the same bell leaves 8 kHz untouched");
    }

    // The shelves work at the top and bottom of the spectrum.
    {
        const auto high = measureGainDb (8000.0, 0.0f, 120.0f, 0.0f, 1000.0f, 1.0f, 6.0f, 4000.0f);
        const auto highDistant = measureGainDb (200.0, 0.0f, 120.0f, 0.0f, 1000.0f, 1.0f, 6.0f, 4000.0f);
        const auto low = measureGainDb (100.0, 6.0f, 500.0f, 0.0f, 1000.0f, 1.0f, 0.0f, 8000.0f);
        const auto lowDistant = measureGainDb (6000.0, 6.0f, 500.0f, 0.0f, 1000.0f, 1.0f, 0.0f, 8000.0f);

        check (std::abs (high - 6.0) < 1.5,
               "a +6 dB high shelf at 4 kHz lifts 8 kHz by 6 dB");
        check (std::abs (highDistant) < 0.5,
               "the high shelf leaves 200 Hz untouched");
        check (std::abs (low - 6.0) < 1.5,
               "a +6 dB low shelf at 500 Hz lifts 100 Hz by 6 dB");
        check (std::abs (lowDistant) < 0.5,
               "the low shelf leaves 6 kHz untouched");
    }

    // The output trim scales the wet path.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto reference = makeSine (1000.0, 1.0, 0.25f);
        auto processed = reference;
        processAll (processor, processed);

        check (std::abs (gainDb (reference, processed, 0) + 6.0) < 0.5,
               "a -6 dB output trim drops the wet path by 6 dB");
    }

    // Bypass returns the delayed dry signal, whichever route the host takes.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bellGain, 12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto reference = makeNoise ((int) sampleRate, 0.25f);
        auto processed = reference;
        processAll (processor, processed);

        check (delayedDifference (reference, processed, 0) < 1.0e-5f,
               "the bypass parameter returns the delayed input");

        MyFirstLinearPhaseEQAudioProcessor hostBypassed;
        setParameterValue (hostBypassed, ParamIDs::bellGain, 12.0f);
        prepare (hostBypassed);

        auto hostProcessed = reference;
        processAll (hostBypassed, hostProcessed, true);

        check (delayedDifference (reference, hostProcessed, 0) < 1.0e-5f,
               "processBlockBypassed returns the delayed input");
    }

    // Silence must stay silent (no NaN, no denormal noise).
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) sampleRate);
        silence.clear();
        processAll (processor, silence);

        juce::AudioBuffer<float> expected (2, (int) sampleRate);
        expected.clear();

        check (buffersMatch (silence, expected),
               "silence in stays silence out");
    }

    // Layout support: mono and stereo, nothing wider.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::create5point1(),
                               juce::AudioChannelSet::create5point1())),
               "surround layouts are rejected");
    }

    // Parameter display strings round-trip through the parser.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        auto* frequency = processor.getValueTreeState().getParameter (ParamIDs::bellFreq);

        const auto text = frequency->getText (frequency->convertTo0to1 (1000.0f), 32);
        const auto parsed = frequency->convertFrom0to1 (frequency->getValueForText (text));

        check (std::abs (parsed - 1000.0f) < 1.0f,
               "the frequency display text parses back to 1000 Hz");
    }

    // State save / restore keeps the band settings.
    {
        MyFirstLinearPhaseEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bellGain, -4.5f);
        setParameterValue (processor, ParamIDs::highFreq, 6000.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstLinearPhaseEQAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* gain = restored.getValueTreeState().getParameter (ParamIDs::bellGain);
        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::highFreq);

        check (std::abs (gain->convertFrom0to1 (gain->getValue()) + 4.5f) < 0.1f,
               "the bell gain survives a state round-trip");
        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 6000.0f) < 10.0f,
               "the shelf frequency survives a state round-trip");
    }

    return report();
}
