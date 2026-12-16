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

    void setParameterValue (MyFirstDeReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeReverbAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeReverbAudioProcessor& processor,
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

    /** A note held for 100 ms that then dies away exponentially, which is the
        shape a reverb tail has once the direct sound has gone. */
    juce::AudioBuffer<float> makeDecayingTone (double tauSeconds, double seconds,
                                               float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        const auto sustainSamples = (int) (sampleRate * 0.1);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * 1000.0 / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto envelope = i < sustainSamples
                                          ? 1.0
                                          : std::exp (-(double) (i - sustainSamples)
                                                      / (tauSeconds * sampleRate));
                samples[i] = (float) (amplitude * envelope * std::sin (increment * i));
            }
        }

        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) juce::jmax (1, length));
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return juce::Decibels::gainToDecibels (
            (float) std::sqrt (sum / (double) juce::jmax (1, length * buffer.getNumChannels())),
            -200.0);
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

    /** Runs the same input at Amount 0 and at the requested Amount, and returns
        how much the window was pulled down in dB. */
    double reductionDb (const juce::AudioBuffer<float>& input,
                        float amount,
                        float sensitivity,
                        float tailMs,
                        int windowStart,
                        int windowLength)
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, amount);
        setParameterValue (processor, ParamIDs::sensitivity, sensitivity);
        setParameterValue (processor, ParamIDs::tail, tailMs);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = input;
        processAll (processor, buffer);

        MyFirstDeReverbAudioProcessor reference;
        setParameterValue (reference, ParamIDs::amount, 0.0f);
        prepare (reference);

        auto dry = input;
        processAll (reference, dry);

        return rmsDb (dry, windowStart, windowLength) - rmsDb (buffer, windowStart, windowLength);
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        auto buffer = makeDecayingTone (0.25, 0.5);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "amount at 0 % passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeDecayingTone (0.25, 0.5);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeDecayingTone (0.25, 0.5);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeDecayingTone (0.25, 0.5);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeDecayingTone (0.25, 0.5);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    // A sustained note holds its level, so the detector has to leave it alone
    // even at the most sensitive setting: this is not a gate.
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        auto reference = buffer;

        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.5);
        const auto length = (int) (sampleRate * 0.4);
        const auto differenceDb = rmsDb (reference, start, length) - rmsDb (buffer, start, length);

        check (std::abs (differenceDb) < 0.3,
               "a sustained tone keeps its level at full amount and sensitivity");
    }

    //--------------------------------------------------------------------------
    // The tail after the note stops is what the plugin is for.
    {
        const auto signal = makeDecayingTone (0.25, 1.4);
        const auto reduction = reductionDb (signal, 100.0f, 100.0f, 300.0f,
                                            (int) (sampleRate * 0.4),
                                            (int) (sampleRate * 0.5));

        check (reduction > 10.0, "a decaying tail is pulled down by more than 10 dB");
    }

    //--------------------------------------------------------------------------
    {
        const auto signal = makeDecayingTone (0.25, 1.4);
        const auto change = reductionDb (signal, 100.0f, 100.0f, 300.0f,
                                         0, (int) (sampleRate * 0.1));

        check (std::abs (change) < 1.0, "the held part of the note is left alone");
    }

    //--------------------------------------------------------------------------
    // A slow tail only reads as a tail once the comparison window is long
    // enough, which is what the Tail control is for.
    {
        const auto signal = makeDecayingTone (1.0, 2.0);
        const auto shortWindow = reductionDb (signal, 100.0f, 100.0f, 300.0f,
                                              (int) (sampleRate * 0.8),
                                              (int) (sampleRate * 0.5));
        const auto longWindow = reductionDb (signal, 100.0f, 100.0f, 800.0f,
                                             (int) (sampleRate * 0.8),
                                             (int) (sampleRate * 0.5));

        check (longWindow > 6.0, "a long tail is reduced once Tail covers it");
        check (longWindow > shortWindow + 1.0, "a longer Tail reduces a slow tail more");
    }

    //--------------------------------------------------------------------------
    // Each channel has its own detector: a steady pad must not be ducked just
    // because the other channel is ringing out.
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 100.0f);
        prepare (processor);

        auto buffer = makeDecayingTone (0.25, 1.4);

        const auto increment = 2.0 * juce::MathConstants<double>::pi * 1000.0 / sampleRate;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (1, i, (float) (0.5 * std::sin (increment * i)));

        auto reference = buffer;
        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.4);
        const auto length = (int) (sampleRate * 0.5);

        const auto leftDb = juce::Decibels::gainToDecibels (
            (float) (rms (buffer, 0, start, length) / juce::jmax (1.0e-9, rms (reference, 0, start, length))));
        const auto rightDb = juce::Decibels::gainToDecibels (
            (float) (rms (buffer, 1, start, length) / juce::jmax (1.0e-9, rms (reference, 1, start, length))));

        check (leftDb < -6.0, "the channel with the tail is reduced");
        check (std::abs (rightDb) < 0.3, "the steady channel keeps its level");
    }

    //--------------------------------------------------------------------------
    // The follower and the history have to settle at zero, not into denormals.
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 100.0f);
        prepare (processor);

        auto buffer = makeDecayingTone (0.25, 0.5);
        processAll (processor, buffer);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 1.0));
        silence.clear();
        processAll (processor, silence);

        check (isFinite (silence) && silence.getMagnitude (0, silence.getNumSamples()) < 1.0e-9f,
               "silence after a tail stays silent and finite");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value,
    // so the millisecond label has to parse back.
    {
        MyFirstDeReverbAudioProcessor processor;
        auto* tail = processor.getValueTreeState().getParameter (ParamIDs::tail);

        for (const auto value : { 50.0f, 120.0f, 300.0f, 799.5f, 800.0f })
        {
            const auto first = tail->getText (tail->convertTo0to1 (value), 32);
            const auto back = tail->convertFrom0to1 (tail->getValueForText (first));
            const auto second = tail->getText (tail->convertTo0to1 (back), 32);
            const auto message = "tail text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 73.0f);
        setParameterValue (processor, ParamIDs::tail, 250.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeReverbAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* amount = restored.getValueTreeState().getParameter (ParamIDs::amount);
        auto* tail = restored.getValueTreeState().getParameter (ParamIDs::tail);

        check (std::abs (amount->convertFrom0to1 (amount->getValue()) - 73.0f) < 0.05f
                   && std::abs (tail->convertFrom0to1 (tail->getValue()) - 250.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    //--------------------------------------------------------------------------
    // Mono is a supported layout, and the history has to follow the channel
    // count the host actually prepares.
    {
        MyFirstDeReverbAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameterValue (processor, ParamIDs::amount, 100.0f);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.5f);

        processAll (processor, buffer);

        check (isFinite (buffer) && buffer.getMagnitude (0, buffer.getNumSamples()) > 0.1f,
               "a mono buffer is processed without breaking the detector");
    }

    return report();
}
