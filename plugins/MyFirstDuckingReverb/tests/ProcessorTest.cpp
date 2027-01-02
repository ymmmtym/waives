// Headless test driver: drives the real AudioProcessor through processBlock()
// without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstDuckingReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDuckingReverbAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDuckingReverbAudioProcessor& processor,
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

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = start; i < start + length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) juce::jmax (1, length));
    }

    bool allFiniteAndBounded (const juce::AudioBuffer<float>& buffer, float limit)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]) || std::abs (samples[i]) > limit)
                    return false;
        }

        return true;
    }

    juce::AudioBuffer<float> makeBurstThenSilence (double burstSeconds, double silenceSeconds,
                                                   double frequency, float amplitude)
    {
        const auto burstSamples = (int) (sampleRate * burstSeconds);
        const auto totalSamples = burstSamples + (int) (sampleRate * silenceSeconds);

        juce::AudioBuffer<float> buffer (2, totalSamples);
        buffer.clear();

        juce::AudioBuffer<float> burst (2, burstSamples);
        fillWithSine (burst, frequency, sampleRate);
        burst.applyGain (amplitude);

        for (int channel = 0; channel < 2; ++channel)
            buffer.copyFrom (channel, 0, burst, channel, 0, burstSamples);

        return buffer;
    }
}

//==============================================================================
int main()
{
    // Buses: mono and stereo in-place, nothing else.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        const auto stereo = makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo());
        const auto mono   = makeLayout (juce::AudioChannelSet::mono(),   juce::AudioChannelSet::mono());
        const auto split  = makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono());

        check (processor.isBusesLayoutSupported (stereo), "stereo in/out is supported");
        check (processor.isBusesLayoutSupported (mono), "mono in/out is supported");
        check (! processor.isBusesLayoutSupported (split), "stereo in / mono out is rejected");
        check (processor.getLatencySamples() == 0, "the reverb reports zero latency");
    }

    // A bypassed plugin, whether by parameter or by the host, returns the input.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "the bypass parameter returns the input bit for bit");
    }

    {
        MyFirstDuckingReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 0.0f),
               "processBlockBypassed() returns the input bit for bit");
    }

    // A settled 0 % mix is a pass-through whatever Output says.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0e-6f),
               "0 % mix leaves the input untouched even with Output at +12 dB");
    }

    // The tail outlives the input.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::duck, 0.0f);
        setParameterValue (processor, ParamIDs::size, 6.0f);
        prepare (processor);

        auto buffer = makeBurstThenSilence (0.1, 1.2, 200.0, 0.5f);
        processAll (processor, buffer);

        const auto burstSamples = (int) (0.1 * sampleRate);
        const auto window = (int) (0.1 * sampleRate);
        const auto lateStart = burstSamples + (int) (1.0 * sampleRate);

        const auto earlyTail = rms (buffer, 0, burstSamples, window);
        const auto lateTail  = rms (buffer, 0, lateStart, window);

        check (earlyTail > 1.0e-3, "the wet path keeps ringing after the burst stops");
        check (lateTail < earlyTail, "the tail decays over time");
        check (lateTail > 1.0e-5, "a 6 s size still has energy one second after the burst");
    }

    // A longer Size means a longer tail at the same point in time.
    {
        auto tailAt = [] (float sizeSeconds)
        {
            MyFirstDuckingReverbAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::duck, 0.0f);
            setParameterValue (processor, ParamIDs::tone, 12000.0f);
            setParameterValue (processor, ParamIDs::size, sizeSeconds);
            prepare (processor);

            auto buffer = makeBurstThenSilence (0.1, 1.2, 200.0, 0.5f);
            processAll (processor, buffer);

            const auto start = (int) (0.1 * sampleRate) + (int) (0.7 * sampleRate);
            return rms (buffer, 0, start, (int) (0.1 * sampleRate));
        };

        const auto shortTail = tailAt (1.0f);
        const auto longTail  = tailAt (8.0f);

        check (longTail > 2.0 * shortTail,
               "a longer Size leaves more tail 0.7 s after the burst");
    }

    // Ducking holds the wet path down while the input is loud.
    {
        auto wetLevel = [] (float duckPercent)
        {
            MyFirstDuckingReverbAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::duck, duckPercent);
            setParameterValue (processor, ParamIDs::release, 100.0f);
            prepare (processor);

            juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 2.0));
            fillWithSine (buffer, 300.0, sampleRate);
            buffer.applyGain (0.5f);

            processAll (processor, buffer);

            return rms (buffer, 0, (int) (sampleRate * 1.5), (int) (sampleRate * 0.5));
        };

        const auto plainWet = wetLevel (0.0f);
        const auto duckedWet = wetLevel (100.0f);

        check (plainWet > 1.0e-3, "the unducked wet path passes the reverb tail");
        check (duckedWet < 0.1 * plainWet,
               "100 % duck holds the wet path more than 20 dB down on a loud input");
    }

    // The reported duck gain is what the meter shows.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::duck, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 300.0, sampleRate);
        buffer.applyGain (0.5f);

        processAll (processor, buffer);

        check (processor.getDuckGain() < 0.1f, "the duck gain meter follows the duck");
    }

    // Mono in / mono out works and stays finite.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::duck, 0.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 440.0, sampleRate);

        processAll (processor, buffer);

        check (allFiniteAndBounded (buffer, 8.0f), "mono processing stays finite and bounded");
    }

    // Extreme settings must not run away: every comb clamps its own feedback.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 12.0f);
        setParameterValue (processor, ParamIDs::tone, 800.0f);
        setParameterValue (processor, ParamIDs::duck, 100.0f);
        setParameterValue (processor, ParamIDs::release, 1000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 5.0));
        fillWithSine (buffer, 55.0, sampleRate);

        processAll (processor, buffer);

        check (allFiniteAndBounded (buffer, 16.0f),
               "5 s of a full-scale sine at the longest Size does not blow up");
    }

    // The state round-trip keeps the parameters.
    {
        MyFirstDuckingReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 42.0f);
        setParameterValue (processor, ParamIDs::duck, 77.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDuckingReverbAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto mix  = restored.getValueTreeState().getRawParameterValue (ParamIDs::mix)->load();
        const auto duck = restored.getValueTreeState().getRawParameterValue (ParamIDs::duck)->load();

        check (std::abs (mix - 42.0f) < 0.01f && std::abs (duck - 77.0f) < 0.01f,
               "saving and restoring the state keeps Mix and Duck");
    }

    return report();
}
