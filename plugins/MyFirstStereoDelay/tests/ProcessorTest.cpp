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

    void setParameterValue (MyFirstStereoDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setBoolParameter (MyFirstStereoDelayAudioProcessor& processor,
                           const char* parameterID,
                           bool value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void prepare (MyFirstStereoDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstStereoDelayAudioProcessor& processor,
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

    float peakAbs (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        int best = start;
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
        {
            const auto value = std::abs (buffer.getSample (channel, start + i));

            if (value > peak)
            {
                peak = value;
                best = start + i;
            }
        }

        return best;
    }

    float peakAbsAll (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, peakAbs (buffer, channel, 0, buffer.getNumSamples()));

        return peak;
    }

    struct Settings
    {
        float timeMs = 100.0f;
        float feedback = 0.0f;
        float lowCut = 20.0f;
        float highCut = 18000.0f;
        float mix = 100.0f;
        bool pingPong = false;
    };

    /** Runs a unit impulse at sample 0 through a freshly prepared processor. */
    juce::AudioBuffer<float> runImpulse (const Settings& settings,
                                         int numSamples = 16000,
                                         bool leftOnly = true)
    {
        MyFirstStereoDelayAudioProcessor processor;

        setParameterValue (processor, ParamIDs::time, settings.timeMs);
        setParameterValue (processor, ParamIDs::feedback, settings.feedback);
        setParameterValue (processor, ParamIDs::lowCut, settings.lowCut);
        setParameterValue (processor, ParamIDs::highCut, settings.highCut);
        setParameterValue (processor, ParamIDs::mix, settings.mix);
        setBoolParameter (processor, ParamIDs::pingPong, settings.pingPong);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        if (! leftOnly)
            buffer.setSample (1, 0, 1.0f);

        processAll (processor, buffer);
        return buffer;
    }
}

//==============================================================================
int main()
{
    // The delay reports no latency, so the host has nothing to compensate.
    {
        MyFirstStereoDelayAudioProcessor processor;
        check (processor.getLatencySamples() == 0,
               "the delay reports zero latency");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "a stereo layout is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "a mono layout is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "a mismatched input and output layout is rejected");
    }

    // Bypass through the parameter: prepareToPlay() starts the wet ramp at zero,
    // so the output is the untouched input from the first sample.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 120.0f);
        setParameterValue (processor, ParamIDs::mix, 40.0f);
        setBoolParameter (processor, ParamIDs::bypass, true);
        prepare (processor);

        auto dry = makeSine (220.0, 0.5);
        auto buffer = dry;
        processAll (processor, buffer);

        check (buffersMatch (dry, buffer),
               "the bypass parameter passes the input through bit-exactly");
    }

    // Host bypass: the mix is set to zero first (the convention the other
    // plugins' tests follow), then processBlockBypassed() is called directly.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 120.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto dry = makeSine (220.0, 0.5);
        auto buffer = dry;
        processAll (processor, buffer, true);

        check (buffersMatch (dry, buffer),
               "the host bypass passes the input through bit-exactly");
    }

    // Silence must not produce a tail or a NaN out of an empty line.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::feedback, 80.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 48000);
        buffer.clear();
        processAll (processor, buffer);

        check (peakAbsAll (buffer) <= 0.0f,
               "silence in stays silence out");
    }

    // The first echo lands one delay time after the input, and the TIME
    // parameter actually moves it.
    {
        struct TimeCase
        {
            float milliseconds;
            const char* timingCheck;
            const char* amplitudeCheck;
        };

        const TimeCase cases[] = {
            { 100.0f, "the first echo lands exactly 100 ms later",
                      "the first echo keeps the input amplitude (100 ms)" },
            { 250.0f, "the first echo lands exactly 250 ms later",
                      "the first echo keeps the input amplitude (250 ms)" },
        };

        for (const auto& timeCase : cases)
        {
            const auto buffer = runImpulse ({ timeCase.milliseconds, 0.0f, 20.0f, 18000.0f, 100.0f, false });

            const auto expected = (int) std::lround (timeCase.milliseconds * 0.001 * sampleRate);
            const auto index = peakIndex (buffer, 0, 0, buffer.getNumSamples());
            const auto amplitude = buffer.getSample (0, expected);

            check (index == expected, timeCase.timingCheck);
            check (std::abs (amplitude - 1.0f) < 1.0e-4f,
                   (juce::String (timeCase.amplitudeCheck) + " ("
                    + juce::String (amplitude, 6) + ")").toRawUTF8());
        }
    }

    // Feedback repeats decay, and the filter in the feedback path is what the
    // repeat is shaped by.
    {
        const auto buffer = runImpulse ({ 100.0f, 50.0f, 20.0f, 18000.0f, 100.0f, false });

        const auto first = peakAbs (buffer, 0, 4700, 200);
        const auto second = peakAbs (buffer, 0, 9500, 200);

        check (std::abs (first - 1.0f) < 1.0e-4f,
               (juce::String ("the first repeat is the untouched input (")
                + juce::String (first, 6) + ")").toRawUTF8());
        check (second > 0.15f && second < 0.6f,
               "the second repeat decays to roughly half with 50 % feedback");
    }

    // Ping-pong: a left-only input alternates left, right, left...
    {
        const auto buffer = runImpulse ({ 100.0f, 50.0f, 20.0f, 18000.0f, 100.0f, true });

        check (peakAbs (buffer, 0, 4700, 200) > 0.9f,
               "ping-pong puts the first repeat on the input channel");
        check (peakAbs (buffer, 1, 4700, 200) < 1.0e-6f,
               "ping-pong keeps the opposite channel quiet on the first repeat");
        check (peakAbs (buffer, 1, 9500, 200) > 0.1f,
               "ping-pong moves the second repeat to the other channel");
        check (peakAbs (buffer, 0, 9500, 200) < 1.0e-6f,
               "ping-pong leaves the input channel quiet on the second repeat");
    }

    // With ping-pong off each side repeats on its own, so a left-only input
    // never reaches the right channel.
    {
        const auto buffer = runImpulse ({ 100.0f, 50.0f, 20.0f, 18000.0f, 100.0f, false });

        check (peakAbs (buffer, 1, 0, buffer.getNumSamples()) < 1.0e-6f,
               "without ping-pong a left-only input stays on the left");
        check (peakAbs (buffer, 0, 9500, 200) > 0.1f,
               "without ping-pong the left channel keeps repeating");
    }

    // The low-pass in the feedback path has to darken the repeats.
    {
        const auto bright = runImpulse ({ 100.0f, 50.0f, 20.0f, 18000.0f, 100.0f, false });
        const auto dark   = runImpulse ({ 100.0f, 50.0f, 20.0f, 1000.0f, 100.0f, false });

        check (peakAbs (dark, 0, 9500, 400) < 0.05f,
               "a 1 kHz high cut removes most of the second repeat");
        check (peakAbs (dark, 0, 9500, 400) < peakAbs (bright, 0, 9500, 400) * 0.5f,
               "the high cut darkens the repeat compared with 18 kHz");
    }

    // High feedback must stay bounded: a 95 % loop with unity-gain filters is
    // stable, but a broken feedback sign or gain would run away.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 50.0f);
        setParameterValue (processor, ParamIDs::feedback, 95.0f);
        setParameterValue (processor, ParamIDs::lowCut, 20.0f);
        setParameterValue (processor, ParamIDs::highCut, 18000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setBoolParameter (processor, ParamIDs::pingPong, true);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 5.0));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = 0.5f * std::sin (0.01f * (float) (i + channel));
        }

        processAll (processor, buffer);

        const auto peak = peakAbsAll (buffer);
        check (std::isfinite (peak) && peak < 25.0f,
               "95 % feedback stays bounded and finite over five seconds");
    }

    // A mono session must work: only one line is used and the cross-feed is off.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 40.0f);
        setParameterValue (processor, ParamIDs::mix, 50.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 16000);
        fillWithSine (buffer, 440.0, sampleRate);
        processAll (processor, buffer);

        check (std::isfinite (peakAbsAll (buffer)) && peakAbsAll (buffer) < 2.0f,
               "a mono buffer is processed and stays finite");
    }

    // Mix at zero is a plain pass-through, which is the dry side of the knob.
    {
        MyFirstStereoDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto dry = makeSine (220.0, 0.25);
        auto buffer = dry;
        processAll (processor, buffer);

        check (buffersMatch (dry, buffer),
               "mix at zero passes the input through bit-exactly");
    }

    return report();
}
