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

    void setParameterValue (MyFirstMultibandDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setBoolParameter (MyFirstMultibandDelayAudioProcessor& processor,
                           const char* parameterID,
                           bool value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void prepare (MyFirstMultibandDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandDelayAudioProcessor& processor,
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

    /** A sine burst followed by silence, so each echo is separated from the next. */
    juce::AudioBuffer<float> makeBurst (double frequency, double burstSeconds,
                                        double totalSeconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * totalSeconds));
        buffer.clear();

        const auto burstSamples = juce::jmin (buffer.getNumSamples(),
                                              (int) (sampleRate * burstSeconds));
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        // A hard start or stop is broadband and would leak through the band
        // filters as a click; a short raised-cosine fade keeps each test
        // measuring the steady-state band routing instead.
        const auto fadeSamples = juce::jmax (1, juce::jmin (burstSamples / 2,
                                                           (int) (sampleRate * 0.01)));

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < burstSamples; ++i)
            {
                auto envelope = 1.0f;

                if (i < fadeSamples)
                    envelope = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi
                                                       * (float) i / (float) fadeSamples);
                else if (i >= burstSamples - fadeSamples)
                    envelope = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi
                                                       * (float) (burstSamples - 1 - i)
                                                       / (float) fadeSamples);

                samples[i] = amplitude * envelope * (float) std::sin (increment * i);
            }
        }

        return buffer;
    }

    float peakAbs (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    float peakAbsAll (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, peakAbs (buffer, channel, 0, buffer.getNumSamples()));

        return peak;
    }

    /** First sample above `threshold`; -1 when the buffer never crosses it. */
    int firstSampleAbove (const juce::AudioBuffer<float>& buffer, int channel, float threshold)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (channel, i)) > threshold)
                return i;

        return -1;
    }

    struct Settings
    {
        float lowTime = 100.0f;
        float midTime = 200.0f;
        float highTime = 300.0f;
        float lowFeedback = 0.0f;
        float midFeedback = 0.0f;
        float highFeedback = 0.0f;
        float lowLevel = 100.0f;
        float midLevel = 100.0f;
        float highLevel = 100.0f;
        float lowCrossover = 200.0f;
        float highCrossover = 2000.0f;
        float mix = 100.0f;
        bool bypass = false;
    };

    juce::AudioBuffer<float> runBurst (const Settings& settings,
                                       double frequency,
                                       double burstSeconds,
                                       double totalSeconds)
    {
        MyFirstMultibandDelayAudioProcessor processor;

        setParameterValue (processor, ParamIDs::lowTime, settings.lowTime);
        setParameterValue (processor, ParamIDs::midTime, settings.midTime);
        setParameterValue (processor, ParamIDs::highTime, settings.highTime);
        setParameterValue (processor, ParamIDs::lowFeedback, settings.lowFeedback);
        setParameterValue (processor, ParamIDs::midFeedback, settings.midFeedback);
        setParameterValue (processor, ParamIDs::highFeedback, settings.highFeedback);
        setParameterValue (processor, ParamIDs::lowLevel, settings.lowLevel);
        setParameterValue (processor, ParamIDs::midLevel, settings.midLevel);
        setParameterValue (processor, ParamIDs::highLevel, settings.highLevel);
        setParameterValue (processor, ParamIDs::lowCrossover, settings.lowCrossover);
        setParameterValue (processor, ParamIDs::highCrossover, settings.highCrossover);
        setParameterValue (processor, ParamIDs::mix, settings.mix);
        setBoolParameter (processor, ParamIDs::bypass, settings.bypass);

        prepare (processor);

        auto buffer = makeBurst (frequency, burstSeconds, totalSeconds);
        processAll (processor, buffer);
        return buffer;
    }

    int expectedSamples (float milliseconds)
    {
        return (int) std::lround (milliseconds * 0.001 * sampleRate);
    }
}

//==============================================================================
int main()
{
    // The delay reports no latency, so the host has nothing to compensate.
    {
        MyFirstMultibandDelayAudioProcessor processor;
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
        MyFirstMultibandDelayAudioProcessor processor;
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
        MyFirstMultibandDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto dry = makeSine (220.0, 0.5);
        auto buffer = dry;
        processAll (processor, buffer, true);

        check (buffersMatch (dry, buffer),
               "the host bypass passes the input through bit-exactly");
    }

    // Silence must not produce a tail or a NaN out of empty lines.
    {
        MyFirstMultibandDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowFeedback, 80.0f);
        setParameterValue (processor, ParamIDs::midFeedback, 80.0f);
        setParameterValue (processor, ParamIDs::highFeedback, 80.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 48000);
        buffer.clear();
        processAll (processor, buffer);

        check (peakAbsAll (buffer) <= 0.0f,
               "silence in stays silence out");
    }

    // Mix at zero is a plain pass-through, which is the dry side of the knob.
    {
        MyFirstMultibandDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto dry = makeSine (220.0, 0.25);
        auto buffer = dry;
        processAll (processor, buffer);

        check (buffersMatch (dry, buffer),
               "mix at zero passes the input through bit-exactly");
    }

    // Each band's first echo lands at that band's own delay time. The other
    // bands are muted so the measurement is unambiguous.
    {
        struct BandCase
        {
            double frequency;
            float delayMs;
            const char* timingCheck;
        };

        const BandCase cases[] = {
            {   80.0, 100.0f, "the low band echoes at the low delay time" },
            {  800.0, 200.0f, "the mid band echoes at the mid delay time" },
            { 6000.0, 300.0f, "the high band echoes at the high delay time" },
        };

        for (const auto& bandCase : cases)
        {
            Settings settings;
            settings.lowTime = 100.0f;
            settings.midTime = 200.0f;
            settings.highTime = 300.0f;
            settings.lowLevel = bandCase.frequency < 200.0 ? 100.0f : 0.0f;
            settings.midLevel = (bandCase.frequency >= 200.0 && bandCase.frequency < 2000.0) ? 100.0f : 0.0f;
            settings.highLevel = bandCase.frequency >= 2000.0 ? 100.0f : 0.0f;

            const auto buffer = runBurst (settings, bandCase.frequency, 0.05, 0.7);
            const auto onset = firstSampleAbove (buffer, 0, 0.02f);
            const auto expected = expectedSamples (bandCase.delayMs);

            check (onset >= expected - 256 && onset <= expected + 256,
                   (juce::String (bandCase.timingCheck) + " (onset " + juce::String (onset)
                    + ", expected " + juce::String (expected) + ")").toRawUTF8());
        }
    }

    // The crossover really routes the energy: a high-frequency burst must not
    // appear in a low-band-only output, and the reverse.
    {
        Settings lowOnly;
        lowOnly.lowLevel = 100.0f;
        lowOnly.midLevel = 0.0f;
        lowOnly.highLevel = 0.0f;

        Settings highOnly;
        highOnly.lowLevel = 0.0f;
        highOnly.midLevel = 0.0f;
        highOnly.highLevel = 100.0f;

        const auto lowBandWithHighInput = runBurst (lowOnly, 6000.0, 0.05, 0.7);
        const auto highBandWithLowInput = runBurst (highOnly, 80.0, 0.05, 0.7);

        check (peakAbsAll (lowBandWithHighInput) < 0.02f,
               "the low band rejects a 6 kHz burst");
        check (peakAbsAll (highBandWithLowInput) < 0.02f,
               "the high band rejects an 80 Hz burst");
    }

    // Moving the low crossover moves a 300 Hz tone from the low band to the mid
    // band. Only the low band is audible, so the level drop proves the split.
    {
        Settings wideLow;
        wideLow.lowCrossover = 500.0f;
        wideLow.lowLevel = 100.0f;
        wideLow.midLevel = 0.0f;
        wideLow.highLevel = 0.0f;

        Settings narrowLow = wideLow;
        narrowLow.lowCrossover = 100.0f;

        const auto wide = runBurst (wideLow, 300.0, 0.05, 0.7);
        const auto narrow = runBurst (narrowLow, 300.0, 0.05, 0.7);

        check (peakAbsAll (wide) > 0.2f,
               "a 500 Hz low crossover keeps 300 Hz in the low band");
        check (peakAbsAll (narrow) < 0.02f,
               "a 100 Hz low crossover moves 300 Hz out of the low band");
    }

    // Feedback repeats decay at the feedback amount.
    {
        Settings settings;
        settings.lowLevel = 100.0f;
        settings.midLevel = 0.0f;
        settings.highLevel = 0.0f;
        settings.lowTime = 100.0f;
        settings.lowFeedback = 50.0f;

        const auto buffer = runBurst (settings, 80.0, 0.02, 1.0);

        const auto first  = peakAbs (buffer, 0, expectedSamples (100.0f) - 512, 1024);
        const auto second = peakAbs (buffer, 0, expectedSamples (200.0f) - 512, 1024);
        const auto third  = peakAbs (buffer, 0, expectedSamples (300.0f) - 512, 1024);

        check (first > 0.2f,
               "the first echo is audible");
        check (second > first * 0.3f && second < first * 0.7f,
               "50 % feedback halves the second echo");
        check (third < second && third > 0.0f,
               "the third echo keeps decaying");
    }

    // High feedback must stay bounded: a 90 % loop with unity-gain filters is
    // stable, but a broken feedback sign or gain would run away.
    {
        MyFirstMultibandDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowFeedback, 90.0f);
        setParameterValue (processor, ParamIDs::midFeedback, 90.0f);
        setParameterValue (processor, ParamIDs::highFeedback, 90.0f);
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
               "90 % feedback stays bounded and finite over five seconds");
    }

    // A mono session must work: the same processing runs on one channel.
    {
        MyFirstMultibandDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 50.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 16000);
        fillWithSine (buffer, 440.0, sampleRate);
        processAll (processor, buffer);

        check (std::isfinite (peakAbsAll (buffer)) && peakAbsAll (buffer) < 2.0f,
               "a mono buffer is processed and stays finite");
    }

    return report();
}
