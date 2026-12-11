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

    void setParameterValue (MyFirstGranularDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setBoolParameter (MyFirstGranularDelayAudioProcessor& processor,
                           const char* parameterID,
                           bool value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void prepare (MyFirstGranularDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstGranularDelayAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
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

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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

    float rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return (float) std::sqrt (sum / (double) juce::jmax (1, length));
    }

    bool channelsMatch (const juce::AudioBuffer<float>& buffer, float tolerance)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > tolerance)
                return false;

        return true;
    }

    bool regionMatches (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b,
                        int start, int length, float tolerance)
    {
        if (a.getNumChannels() != b.getNumChannels()
            || start < 0 || length < 0
            || start + length > juce::jmin (a.getNumSamples(), b.getNumSamples()))
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto left = a.getSample (channel, start + i);
                const auto right = b.getSample (channel, start + i);

                if (! std::isfinite (left) || ! std::isfinite (right))
                    return false;

                if (std::abs (left - right) > tolerance)
                    return false;
            }

        return true;
    }
}

int main()
{
    // --- the parameter layout the editor and the host both rely on ----------
    {
        MyFirstGranularDelayAudioProcessor processor;

        for (const auto* id : { ParamIDs::position, ParamIDs::size, ParamIDs::density,
                                ParamIDs::spray, ParamIDs::pitch, ParamIDs::spread,
                                ParamIDs::feedback, ParamIDs::mix, ParamIDs::bypass })
            check (processor.getValueTreeState().getParameter (id) != nullptr,
                   "every parameter ID resolves to a parameter");

        check (processor.getTailLengthSeconds() > 0.0,
               "the plugin reports a tail so the host can flush the grains");
        check (processor.getName() == "MyFirstGranularDelay", "getName() matches the target");
        check (processor.hasEditor(), "the plugin has an editor");
    }

    // --- mix at 0 % must not colour the signal ------------------------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.5f);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % is a bit-exact passthrough");
    }

    // --- the bypass parameter and the host bypass both stay clean -----------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setBoolParameter (processor, ParamIDs::bypass, true);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.5f);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter is a bit-exact passthrough");
    }

    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5, 0.5f);
        auto reference = buffer;
        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "processBlockBypassed() is a bit-exact passthrough");
    }

    // A host bypass arriving mid-session ramps the wet path down instead of
    // cutting it, so the check is on the tail once the 20 ms ramp is over.
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0, 0.5f);
        auto reference = buffer;
        processAll (processor, buffer, true);

        const auto start = (int) (sampleRate * 0.1);
        check (regionMatches (buffer, reference, start, buffer.getNumSamples() - start, 1.0e-6f),
               "a host bypass settles back to the dry input after the ramp");
    }

    // --- silence in, silence out, even with a dense cloud -------------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::spray, 200.0f);
        setParameterValue (processor, ParamIDs::density, 40.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) sampleRate);
        silence.clear();
        processAll (processor, silence);

        check (peakAbs (silence, 0, 0, silence.getNumSamples()) < 1.0e-9f
                   && peakAbs (silence, 1, 0, silence.getNumSamples()) < 1.0e-9f,
               "silence in produces silence out");
    }

    // --- a grain cannot be heard before POSITION - SIZE ---------------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::position, 200.0f);
        setParameterValue (processor, ParamIDs::size, 60.0f);
        setParameterValue (processor, ParamIDs::density, 40.0f);
        setParameterValue (processor, ParamIDs::spray, 0.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        setParameterValue (processor, ParamIDs::pitch, 0.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        processAll (processor, buffer);

        const auto early = peakAbs (buffer, 0, 0, (int) (sampleRate * 0.12));
        const auto window = peakAbs (buffer, 0, (int) (sampleRate * 0.12),
                                     (int) (sampleRate * 0.23));

        check (early < 1.0e-4f, "nothing arrives before POSITION");
        check (window > 1.0e-3f, "the impulse arrives once the grain window reaches it");
    }

    // --- zero spray and zero spread keep the two channels identical ---------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::spray, 0.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (330.0, 0.6, 0.5f);
        processAll (processor, buffer);

        check (channelsMatch (buffer, 1.0e-6f),
               "zero spray and zero spread leave both channels identical");
    }

    // --- identical settings give identical output (the RNG is seeded) -------
    {
        MyFirstGranularDelayAudioProcessor first;
        MyFirstGranularDelayAudioProcessor second;

        for (auto* processor : { &first, &second })
        {
            setParameterValue (*processor, ParamIDs::spray, 120.0f);
            setParameterValue (*processor, ParamIDs::spread, 20.0f);
            setParameterValue (*processor, ParamIDs::pitch, 5.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        auto firstBuffer = makeSine (200.0, 0.5, 0.4f);
        auto secondBuffer = firstBuffer;

        processAll (first, firstBuffer);
        processAll (second, secondBuffer);

        check (buffersMatch (firstBuffer, secondBuffer, 1.0e-6f),
               "two instances with the same settings produce the same output");
    }

    // --- the wet path is audible and in a sane range ------------------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 0.5f);
        processAll (processor, buffer);

        const auto level = rms (buffer, 0, (int) (sampleRate * 0.25), (int) (sampleRate * 0.5));

        check (level > 0.02f, "the grain cloud is audible at full mix");
        check (level < 1.5f, "the grain cloud does not run away at full mix");
    }

    // --- heavy feedback stays finite ----------------------------------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::density, 40.0f);
        setParameterValue (processor, ParamIDs::size, 500.0f);
        setParameterValue (processor, ParamIDs::spray, 200.0f);
        setParameterValue (processor, ParamIDs::pitch, 12.0f);
        prepare (processor);

        auto buffer = makeSine (110.0, 2.0, 0.25f);
        processAll (processor, buffer);

        check (allFinite (buffer), "heavy feedback never produces NaN or infinity");
        check (peakAbs (buffer, 0, 0, buffer.getNumSamples()) < 100.0f,
               "heavy feedback stays bounded");
    }

    // --- a second prepareToPlay() at another rate keeps working -------------
    {
        MyFirstGranularDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        processor.setPlayConfigDetails (2, 2, 96000.0, 1024);
        processor.prepareToPlay (96000.0, 1024);

        juce::AudioBuffer<float> buffer (2, 9600);
        fillWithSine (buffer, 500.0, 96000.0);
        processAll (processor, buffer);

        check (allFinite (buffer), "re-preparing at 96 kHz keeps the output finite");
    }

    // --- bus layouts --------------------------------------------------------
    {
        MyFirstGranularDelayAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "a stereo input with a mono output is rejected");
    }

    // --- session state round-trips ------------------------------------------
    {
        MyFirstGranularDelayAudioProcessor source;
        setParameterValue (source, ParamIDs::position, 640.0f);
        setParameterValue (source, ParamIDs::pitch, -7.0f);
        setParameterValue (source, ParamIDs::mix, 82.0f);
        setBoolParameter (source, ParamIDs::bypass, true);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstGranularDelayAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto read = [&restored] (const char* id)
        {
            return restored.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (read (ParamIDs::position) - 640.0f) < 0.5f, "state restores POSITION");
        check (std::abs (read (ParamIDs::pitch) + 7.0f) < 0.05f, "state restores PITCH");
        check (std::abs (read (ParamIDs::mix) - 82.0f) < 0.2f, "state restores MIX");
        check (read (ParamIDs::bypass) > 0.5f, "state restores BYPASS");
    }

    return report();
}
