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
    constexpr double defaultSampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstGatedReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstGatedReverbAudioProcessor& processor,
                  double sampleRate = defaultSampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstGatedReverbAudioProcessor& processor,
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
                                       double sampleRate = defaultSampleRate,
                                       int channels = 2,
                                       float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeImpulse (double seconds,
                                         double sampleRate = defaultSampleRate,
                                         int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        buffer.clear();

        for (int channel = 0; channel < channels; ++channel)
            buffer.setSample (channel, 0, 1.0f);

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

    double worstRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        auto worst = -120.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            worst = juce::jmax (worst, rmsDb (buffer, channel, start, length));

        return worst;
    }

    float peak (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getMagnitude (0, buffer.getNumSamples());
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

int main()
{
    // A dry mix must pass the input through bit for bit.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix 0 % passes the dry signal through unchanged");
    }

    // The bypass parameter must reach the same place as a dry mix.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter returns the dry signal");
    }

    // Host bypass is a separate code path and must fade to the same dry signal.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        auto reference = buffer;
        processAll (processor, buffer, true);

        const auto start = (int) (defaultSampleRate * 0.1);
        const auto length = buffer.getNumSamples() - start;
        juce::AudioBuffer<float> tail (buffer.getArrayOfWritePointers(), 2, start, length);
        juce::AudioBuffer<float> dryTail (reference.getArrayOfWritePointers(), 2, start, length);

        check (buffersMatch (tail, dryTail, 1.0e-6f),
               "processBlockBypassed crossfades to the dry signal");
    }

    // An impulse has to produce a tail that is still there while the gate holds.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 3.0f);
        setParameterValue (processor, ParamIDs::damping, 8000.0f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::hold, 500.0f);
        setParameterValue (processor, ParamIDs::release, 500.0f);
        prepare (processor);

        auto buffer = makeImpulse (0.6);
        processAll (processor, buffer);

        const auto start = (int) (defaultSampleRate * 0.2);
        const auto length = (int) (defaultSampleRate * 0.1);

        check (isFinite (buffer), "the impulse response stays finite");
        check (buffer.getMagnitude (start, length) > 1.0e-4f,
               "the reverb tail is still there 200 ms later while the gate holds");
    }

    // The gate is the point of the plugin: a short hold must cut the tail that a
    // long hold leaves ringing.
    {
        const auto measureGate = [] (float holdMs)
        {
            MyFirstGatedReverbAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::decay, 5.0f);
            setParameterValue (processor, ParamIDs::damping, 12000.0f);
            setParameterValue (processor, ParamIDs::predelay, 0.0f);
            setParameterValue (processor, ParamIDs::threshold, -20.0f);
            setParameterValue (processor, ParamIDs::hold, holdMs);
            setParameterValue (processor, ParamIDs::release, 10.0f);
            prepare (processor);

            auto buffer = makeImpulse (0.5);
            processAll (processor, buffer);

            const auto start = (int) (defaultSampleRate * 0.15);
            const auto length = (int) (defaultSampleRate * 0.1);
            return worstRmsDb (buffer, start, length);
        };

        const auto gatedLevel = measureGate (10.0f);
        const auto heldLevel  = measureGate (500.0f);

        check (gatedLevel < -90.0,
               "a short hold closes the gate and silences the tail");
        check (heldLevel > -80.0,
               "a long hold keeps the tail audible past 150 ms");
        check (heldLevel > gatedLevel + 20.0,
               "hold time is what decides whether the tail survives");
    }

    // Below the threshold the gate must stay shut, so nothing of the reverb leaks.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::hold, 200.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5, defaultSampleRate, 2, 0.01f);   // -40 dBFS
        processAll (processor, buffer);

        check (peak (buffer) < 1.0e-6f,
               "input below the threshold never opens the gate");
    }

    // While the input keeps triggering, the gate must stay open instead of
    // timing out mid-phrase.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::hold, 20.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0, defaultSampleRate, 2, 0.5f);
        processAll (processor, buffer);

        const auto start = (int) (defaultSampleRate * 0.8);
        const auto length = (int) (defaultSampleRate * 0.1);

        check (isFinite (buffer), "a sustained input stays finite");
        check (worstRmsDb (buffer, start, length) > -60.0,
               "a sustained input keeps the gate open");
    }

    // Pre-delay must hold the wet signal back by the dialled amount.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 3.0f);
        setParameterValue (processor, ParamIDs::predelay, 100.0f);
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::hold, 500.0f);
        setParameterValue (processor, ParamIDs::release, 500.0f);
        prepare (processor);

        auto buffer = makeImpulse (0.6);
        processAll (processor, buffer);

        const auto before = buffer.getMagnitude (0, (int) (defaultSampleRate * 0.09));
        const auto after  = buffer.getMagnitude ((int) (defaultSampleRate * 0.15),
                                                 (int) (defaultSampleRate * 0.1));

        check (before < 1.0e-6f, "pre-delay leaves the gap before the reverb silent");
        check (after > 1.0e-4f, "the wet signal arrives after the pre-delay");
    }

    // The gate is timed in milliseconds, so it must close at the same point when
    // the session runs at 96 kHz.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 5.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::hold, 10.0f);
        setParameterValue (processor, ParamIDs::release, 10.0f);
        prepare (processor, 96000.0);

        auto buffer = makeImpulse (0.5, 96000.0);
        processAll (processor, buffer);

        const auto start = (int) (96000.0 * 0.2);
        const auto length = (int) (96000.0 * 0.1);

        check (isFinite (buffer), "96 kHz stays finite");
        check (worstRmsDb (buffer, start, length) < -90.0,
               "the gate closes on the same millisecond schedule at 96 kHz");
    }

    // Mono in / mono out is a supported layout and must not read outside the
    // reverb network.
    {
        MyFirstGatedReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        prepare (processor, defaultSampleRate, 1);

        auto buffer = makeImpulse (0.4, defaultSampleRate, 1);
        processAll (processor, buffer);

        check (isFinite (buffer), "mono processing stays finite");
        check (buffer.getMagnitude ((int) (defaultSampleRate * 0.05),
                                    (int) (defaultSampleRate * 0.05)) > 1.0e-4f,
               "mono processing produces a wet tail");
    }

    return report();
}
