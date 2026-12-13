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

    void setParameterValue (MyFirstCombFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCombFilterAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCombFilterAudioProcessor& processor,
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

    /** RMS of one channel from startSample to the end. */
    double rmsFrom (const juce::AudioBuffer<float>& buffer, int channel, int startSample)
    {
        const auto* samples = buffer.getReadPointer (channel);
        double sum = 0.0;

        for (int i = startSample; i < buffer.getNumSamples(); ++i)
            sum += (double) samples[i] * (double) samples[i];

        const auto count = juce::jmax (1, buffer.getNumSamples() - startSample);
        return std::sqrt (sum / (double) count);
    }

    /** Compares two buffers after the bypass crossfade has finished. */
    bool matchesAfterRamp (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int startSample)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = startSample; i < a.getNumSamples(); ++i)
            {
                const auto left  = a.getSample (channel, i);
                const auto right = b.getSample (channel, i);

                if (! std::isfinite (left) || std::abs (left - right) > 1.0e-6f)
                    return false;
            }

        return true;
    }

    /** Steady-state gain at `frequency`, after the delay line has filled. */
    double gainAt (MyFirstCombFilterAudioProcessor& processor, double frequency)
    {
        auto buffer = makeSine (frequency, 0.5, 0.25f);
        const auto inputRms = rmsFrom (buffer, 0, 0);
        processAll (processor, buffer);

        return rmsFrom (buffer, 0, 4800) / inputRms;
    }

    void setCombParameters (MyFirstCombFilterAudioProcessor& processor,
                            float frequency,
                            float feedbackPercent,
                            float dampingPercent,
                            float polarity)
    {
        setParameterValue (processor, ParamIDs::frequency, frequency);
        setParameterValue (processor, ParamIDs::feedback, feedbackPercent);
        setParameterValue (processor, ParamIDs::damping, dampingPercent);
        setParameterValue (processor, ParamIDs::polarity, polarity);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    // Mix 0 % is the documented dry path.
    {
        MyFirstCombFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "Mix 0 % returns the input unchanged");
    }

    // Parameter bypass.
    {
        MyFirstCombFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the input unchanged");
    }

    // Host bypass.
    {
        MyFirstCombFilterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer, true);

        // The wet mix fades out over 20 ms, so only the settled part is dry.
        check (matchesAfterRamp (buffer, reference, 2000),
               "processBlockBypassed() returns the input once the crossfade settles");
    }

    // Feedforward comb: peaks on multiples of the tuning, notches on the odd
    // half-multiples. 1 kHz at 48 kHz is a 48-sample delay, so no interpolation
    // error is involved and the gains are exact.
    {
        MyFirstCombFilterAudioProcessor processor;
        setCombParameters (processor, 1000.0f, 0.0f, 0.0f, 0.0f);
        prepare (processor);

        const auto notchGain = gainAt (processor, 500.0);
        const auto peakGain  = gainAt (processor, 1000.0);

        check (notchGain < 0.02, "without feedback the odd half-multiple is a null");
        check (std::abs (peakGain - 2.0) < 0.04, "without feedback the tuned frequency gains 6 dB");
    }

    // Feedback: H = (1 + (1 - fb) z^-D) / (1 - fb z^-D), so 50 % lifts the
    // peak from 2x to 3x.
    {
        MyFirstCombFilterAudioProcessor processor;
        setCombParameters (processor, 1000.0f, 50.0f, 0.0f, 0.0f);
        prepare (processor);

        const auto peakGain = gainAt (processor, 1000.0);

        check (std::abs (peakGain - 3.0) < 0.1, "50 % feedback raises the peak to 3x (+9.5 dB)");
    }

    // Invert moves the peaks to the odd half-multiples.
    {
        MyFirstCombFilterAudioProcessor processor;
        setCombParameters (processor, 1000.0f, 0.0f, 0.0f, 1.0f);
        prepare (processor);

        const auto peakGain  = gainAt (processor, 500.0);
        const auto notchGain = gainAt (processor, 1000.0);

        check (std::abs (peakGain - 2.0) < 0.04, "Invert peaks on the odd half-multiple");
        check (notchGain < 0.02, "Invert nulls the tuned frequency itself");
    }

    // Damping lives in the feedback loop, so it must lower the resonant peak.
    {
        MyFirstCombFilterAudioProcessor open;
        setCombParameters (open, 1000.0f, 90.0f, 0.0f, 0.0f);
        prepare (open);

        MyFirstCombFilterAudioProcessor damped;
        setCombParameters (damped, 1000.0f, 90.0f, 100.0f, 0.0f);
        prepare (damped);

        const auto openGain   = gainAt (open, 1000.0);
        const auto dampedGain = gainAt (damped, 1000.0);

        check (dampedGain < openGain * 0.75, "100 % damping tames the resonant peak");
    }

    // 95 % feedback with noise: bounded and finite.
    {
        MyFirstCombFilterAudioProcessor processor;
        setCombParameters (processor, 220.0f, 95.0f, 0.0f, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        juce::Random random (0x5eed);
        float peak = 0.0f;
        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, 0.5f * (random.nextFloat() * 2.0f - 1.0f));

        processAll (processor, buffer);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = buffer.getSample (channel, i);
                finite = finite && std::isfinite (value);
                peak = juce::jmax (peak, std::abs (value));
            }

        check (finite, "95 % feedback never produces a NaN or an infinity");
        check (peak < 9.0f, "95 % feedback stays inside the write clamp");
    }

    // Mono is a supported bus layout.
    {
        MyFirstCombFilterAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::create5point1())),
               "surround is rejected");
    }

    // The state round-trips through the session blob.
    {
        MyFirstCombFilterAudioProcessor processor;
        setCombParameters (processor, 330.0f, 60.0f, 40.0f, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCombFilterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        const auto frequency = apvts.getRawParameterValue (ParamIDs::frequency)->load();
        const auto feedback  = apvts.getRawParameterValue (ParamIDs::feedback)->load();
        const auto polarity  = apvts.getRawParameterValue (ParamIDs::polarity)->load();

        check (std::abs (frequency - 330.0f) < 0.5f, "the tuning survives a state round-trip");
        check (std::abs (feedback - 60.0f) < 0.1f, "the feedback survives a state round-trip");
        check (polarity > 0.5f, "the polarity survives a state round-trip");
    }

    check (MyFirstCombFilterAudioProcessor().getTailLengthSeconds() > 0.0,
           "the feedback tail is reported to the host");

    return report();
}
