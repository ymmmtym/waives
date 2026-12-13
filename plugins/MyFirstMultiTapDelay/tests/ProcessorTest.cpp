// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <array>
#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultiTapDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setBoolParameter (MyFirstMultiTapDelayAudioProcessor& processor,
                           const char* parameterID,
                           bool value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void prepare (MyFirstMultiTapDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultiTapDelayAudioProcessor& processor,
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

    struct TapSetting
    {
        float timeMs = 250.0f;
        float level = 0.0f;
        float pan = 0.0f;
    };

    struct Settings
    {
        std::array<TapSetting, 4> taps {};
        float feedback = 0.0f;
        float lowCut = 20.0f;
        float highCut = 18000.0f;
        float mix = 100.0f;
    };

    Settings singleTap (float timeMs, float level = 100.0f, float pan = 0.0f)
    {
        Settings settings;
        settings.taps[0] = { timeMs, level, pan };
        return settings;
    }

    /** Runs a unit impulse at sample 0 through a freshly prepared processor. */
    juce::AudioBuffer<float> runImpulse (const Settings& settings,
                                         int numSamples = 16000,
                                         bool stereoImpulse = true)
    {
        MyFirstMultiTapDelayAudioProcessor processor;

        const char* timeIDs[]  = { ParamIDs::tap1Time,  ParamIDs::tap2Time,
                                   ParamIDs::tap3Time,  ParamIDs::tap4Time };
        const char* levelIDs[] = { ParamIDs::tap1Level, ParamIDs::tap2Level,
                                   ParamIDs::tap3Level, ParamIDs::tap4Level };
        const char* panIDs[]   = { ParamIDs::tap1Pan,   ParamIDs::tap2Pan,
                                   ParamIDs::tap3Pan,   ParamIDs::tap4Pan };

        for (size_t tap = 0; tap < settings.taps.size(); ++tap)
        {
            setParameterValue (processor, timeIDs[tap], settings.taps[tap].timeMs);
            setParameterValue (processor, levelIDs[tap], settings.taps[tap].level);
            setParameterValue (processor, panIDs[tap], settings.taps[tap].pan);
        }

        setParameterValue (processor, ParamIDs::feedback, settings.feedback);
        setParameterValue (processor, ParamIDs::lowCut, settings.lowCut);
        setParameterValue (processor, ParamIDs::highCut, settings.highCut);
        setParameterValue (processor, ParamIDs::mix, settings.mix);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        if (stereoImpulse)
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
        MyFirstMultiTapDelayAudioProcessor processor;
        check (processor.getLatencySamples() == 0,
               "the multi-tap delay reports zero latency");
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
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tap1Time, 120.0f);
        setParameterValue (processor, ParamIDs::tap1Level, 100.0f);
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
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tap1Time, 120.0f);
        setParameterValue (processor, ParamIDs::tap1Level, 100.0f);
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
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tap1Level, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 80.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 48000);
        buffer.clear();
        processAll (processor, buffer);

        check (peakAbsAll (buffer) <= 0.0f,
               "silence in stays silence out");
    }

    // Each tap lands at its own time, independent of the others.
    {
        struct TimeCase
        {
            float milliseconds;
            const char* timingCheck;
            const char* amplitudeCheck;
        };

        const TimeCase cases[] = {
            { 100.0f, "tap 1 lands exactly 100 ms later",
                      "tap 1 keeps the input amplitude (100 ms)" },
            { 250.0f, "tap 1 lands exactly 250 ms later",
                      "tap 1 keeps the input amplitude (250 ms)" },
        };

        for (const auto& timeCase : cases)
        {
            const auto buffer = runImpulse (singleTap (timeCase.milliseconds));

            const auto expected = (int) std::lround (timeCase.milliseconds * 0.001 * sampleRate);
            const auto index = peakIndex (buffer, 0, 0, buffer.getNumSamples());
            const auto amplitude = buffer.getSample (0, expected);

            check (index == expected, timeCase.timingCheck);
            check (std::abs (amplitude - 1.0f) < 1.0e-4f,
                   (juce::String (timeCase.amplitudeCheck) + " ("
                    + juce::String (amplitude, 6) + ")").toRawUTF8());
        }
    }

    // Two taps at different times both appear, so the taps are independent.
    {
        Settings settings;
        settings.taps[0] = { 80.0f, 100.0f, 0.0f };
        settings.taps[1] = { 160.0f, 100.0f, 0.0f };

        const auto buffer = runImpulse (settings);

        const auto first  = (int) std::lround (0.080 * sampleRate);
        const auto second = (int) std::lround (0.160 * sampleRate);

        check (std::abs (buffer.getSample (0, first) - 1.0f) < 1.0e-4f,
               "the first tap is present at 80 ms");
        check (std::abs (buffer.getSample (0, second) - 1.0f) < 1.0e-4f,
               "the second tap is present at 160 ms");
    }

    // The level knob scales a tap without touching the others.
    {
        const auto buffer = runImpulse (singleTap (100.0f, 50.0f));
        const auto expected = (int) std::lround (0.100 * sampleRate);

        check (std::abs (buffer.getSample (0, expected) - 0.5f) < 1.0e-4f,
               "a tap at 50 % level produces a half-amplitude echo");
    }

    // Pan attenuates the opposite side, so a stereo impulse can be placed.
    {
        const auto hardLeft  = runImpulse (singleTap (100.0f, 100.0f, -100.0f));
        const auto hardRight = runImpulse (singleTap (100.0f, 100.0f, 100.0f));
        const auto expected = (int) std::lround (0.100 * sampleRate);

        check (std::abs (hardLeft.getSample (0, expected) - 1.0f) < 1.0e-4f,
               "a hard-left tap keeps the left channel");
        check (peakAbs (hardLeft, 1, 0, hardLeft.getNumSamples()) < 1.0e-6f,
               "a hard-left tap silences the right channel");
        check (std::abs (hardRight.getSample (1, expected) - 1.0f) < 1.0e-4f,
               "a hard-right tap keeps the right channel");
        check (peakAbs (hardRight, 0, 0, hardRight.getNumSamples()) < 1.0e-6f,
               "a hard-right tap silences the left channel");
    }

    // Feedback repeats the summed taps; the loop stays below unity.
    {
        auto settings = singleTap (100.0f, 100.0f, 0.0f);
        settings.feedback = 50.0f;

        const auto buffer = runImpulse (settings, 32000);
        const auto first  = (int) std::lround (0.100 * sampleRate);
        const auto second = (int) std::lround (0.200 * sampleRate);

        const auto firstPeak  = peakAbs (buffer, 0, first - 4, 9);
        const auto secondPeak = peakAbs (buffer, 0, second - 4, 9);

        check (std::abs (firstPeak - 1.0f) < 1.0e-4f,
               "the first repeat is the untouched input");
        check (secondPeak > 0.15f && secondPeak < 0.5f,
               "50 % feedback produces a quieter second repeat");
    }

    // Mix at zero is a plain pass-through, which is the dry side of the knob.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tap1Time, 100.0f);
        setParameterValue (processor, ParamIDs::tap1Level, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto dry = makeSine (220.0, 0.25);
        auto buffer = dry;
        processAll (processor, buffer);

        check (buffersMatch (dry, buffer),
               "mix at zero passes the input through bit-exactly");
    }

    // A mono session must work: taps are summed without panning.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tap1Time, 100.0f);
        setParameterValue (processor, ParamIDs::tap1Level, 100.0f);
        setParameterValue (processor, ParamIDs::tap2Time, 200.0f);
        setParameterValue (processor, ParamIDs::tap2Level, 50.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 16000);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, 4800) - 1.0f) < 1.0e-4f,
               "a mono session still produces the first tap");
        check (std::abs (buffer.getSample (0, 9600) - 0.5f) < 1.0e-4f,
               "a mono session still produces the second tap");
    }

    // High feedback with all four taps must stay bounded: the feedback gain is
    // divided by the summed tap level, so the loop never exceeds 90 %.
    {
        MyFirstMultiTapDelayAudioProcessor processor;

        const char* levelIDs[] = { ParamIDs::tap1Level, ParamIDs::tap2Level,
                                   ParamIDs::tap3Level, ParamIDs::tap4Level };

        for (auto* id : levelIDs)
            setParameterValue (processor, id, 100.0f);

        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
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
               "90 % feedback with four unity taps stays bounded");
    }

    // State must survive a save and restore.
    {
        MyFirstMultiTapDelayAudioProcessor original;
        setParameterValue (original, ParamIDs::tap2Time, 640.0f);
        setParameterValue (original, ParamIDs::tap3Pan, -80.0f);
        setParameterValue (original, ParamIDs::feedback, 55.0f);

        juce::MemoryBlock state;
        original.getStateInformation (state);

        MyFirstMultiTapDelayAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::tap2Time)->load()
                         - 640.0f) < 1.0e-3f,
               "the state restores a tap time");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::tap3Pan)->load()
                         + 80.0f) < 1.0e-3f,
               "the state restores a tap pan");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::feedback)->load()
                         - 55.0f) < 1.0e-3f,
               "the state restores the feedback amount");
    }

    return report();
}
