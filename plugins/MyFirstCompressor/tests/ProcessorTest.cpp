// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <initializer_list>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCompressorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCompressorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSilence (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (length * buffer.getNumChannels()));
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

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Mix is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::makeup, 12.0f);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200, 0.5f);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Makeup says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::makeup, 12.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200, 0.5f);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Makeup says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        auto settling = makeSilence (0.100);
        processAll (processor, settling, true);

        auto buffer = makeSine (1000.0, 0.200, 0.5f);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // Ratio 1:1 makes the gain computer's slope zero, so it is an identity
        // even for a signal far above the threshold.
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200, 0.5f);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "ratio 1:1 is an exact identity");
    }

    //--------------------------------------------------------------------------
    {
        // A signal well below the threshold must not be touched.
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -10.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200, 0.05f);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "a signal below the threshold passes through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.600, 0.5f);
        auto reference = buffer;

        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.300);
        const auto length = buffer.getNumSamples() - start;
        const auto compressedRms = rms (buffer, start, length);
        const auto referenceRms = rms (reference, start, length);

        check (compressedRms < referenceRms * 0.3,
               "a signal above the threshold is reduced by roughly the ratio");
        check (compressedRms > 0.0 && isFinite (buffer),
               "the compressed signal stays finite and non-zero");
        check (processor.getGainReductionDb() > 15.0f,
               "the gain-reduction meter reports the reduction");
    }

    //--------------------------------------------------------------------------
    {
        // Release: after a loud passage the gain must return, so a quiet signal
        // that follows is no longer reduced.
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto loud = makeSine (1000.0, 0.300, 0.5f);
        processAll (processor, loud);

        check (processor.getGainReductionDb() > 10.0f,
               "the loud passage engages gain reduction");

        auto silence = makeSilence (1.000);
        processAll (processor, silence);

        check (processor.getGainReductionDb() < 1.0f,
               "release lets the gain return toward unity after the signal stops");

        auto quiet = makeSine (1000.0, 0.200, 0.02f);
        auto reference = quiet;
        processAll (processor, quiet);

        const auto quietRms = rms (quiet, 0, quiet.getNumSamples());
        const auto referenceRms = rms (reference, 0, reference.getNumSamples());

        check (referenceRms > 0.0 && std::abs (quietRms / referenceRms - 1.0) < 0.01,
               "a quiet signal after release passes through at unity gain");
    }

    //--------------------------------------------------------------------------
    {
        // A soft knee starts compressing below the threshold; a hard knee
        // leaves that region completely untouched.
        const auto measure = [] (float kneeDb)
        {
            MyFirstCompressorAudioProcessor processor;
            setParameterValue (processor, ParamIDs::threshold, -20.0f);
            setParameterValue (processor, ParamIDs::ratio, 10.0f);
            setParameterValue (processor, ParamIDs::knee, kneeDb);
            setParameterValue (processor, ParamIDs::attack, 1.0f);
            setParameterValue (processor, ParamIDs::release, 100.0f);
            prepare (processor);

            // Peak about 3 dB below the threshold, inside a 12 dB knee.
            auto buffer = makeSine (1000.0, 0.600, 0.07f);
            processAll (processor, buffer);

            const auto start = (int) (sampleRate * 0.300);
            return rms (buffer, start, buffer.getNumSamples() - start);
        };

        const auto soft = measure (12.0f);
        const auto hard = measure (0.0f);

        check (hard > 0.0 && soft < hard * 0.99,
               "a soft knee compresses just below the threshold, a hard knee does not");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;
        prepare (processor);

        auto silence = makeSilence (0.200);
        processAll (processor, silence);

        check (isFinite (silence) && silence.getMagnitude (0, 0, silence.getNumSamples()) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // A very hot input at the top of the ratio range must be tamed, not
        // allowed to run away.
        MyFirstCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.500, 10.0f);
        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.300);
        const auto tailRms = rms (buffer, start, buffer.getNumSamples() - start);

        check (isFinite (buffer) && buffer.getMagnitude (0, 0, buffer.getNumSamples()) <= 10.01f,
               "a very hot input stays finite and bounded");
        check (tailRms < 0.05, "the steady-state output of a very hot input is heavily reduced");
    }

    //--------------------------------------------------------------------------
    {
        // The CLAP validator round-trips every parameter through value -> text
        // -> value -> text, so each displayed string must be a fixed point.
        MyFirstCompressorAudioProcessor processor;
        auto& state = processor.getValueTreeState();

        const std::pair<const char*, std::initializer_list<float>> cases[] = {
            { ParamIDs::threshold, { -60.0f, -20.0f, -0.5f, 0.0f } },
            { ParamIDs::ratio,     { 1.0f, 4.0f, 20.0f } },
            { ParamIDs::attack,    { 0.1f, 10.0f, 200.0f } },
            { ParamIDs::release,   { 10.0f, 100.0f, 2000.0f } },
            { ParamIDs::knee,      { 0.0f, 6.0f, 24.0f } },
            { ParamIDs::sidechain, { 20.0f, 120.0f, 500.0f } },
            { ParamIDs::makeup,    { 0.0f, 12.0f, 24.0f } },
            { ParamIDs::mix,       { 0.0f, 100.0f } },
        };

        for (const auto& entry : cases)
        {
            auto* parameter = state.getParameter (entry.first);

            for (const auto value : entry.second)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);
                const auto message = juce::String (entry.first) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::threshold, -35.5f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 5.0f);
        setParameterValue (processor, ParamIDs::release, 250.0f);
        setParameterValue (processor, ParamIDs::knee, 12.0f);
        setParameterValue (processor, ParamIDs::sidechain, 200.0f);
        setParameterValue (processor, ParamIDs::makeup, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto restoredValue = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (restoredValue (ParamIDs::threshold) + 35.5f) < 0.05f
                   && std::abs (restoredValue (ParamIDs::ratio) - 8.0f) < 0.05f
                   && std::abs (restoredValue (ParamIDs::release) - 250.0f) < 0.5f
                   && std::abs (restoredValue (ParamIDs::mix) - 70.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCompressorAudioProcessor processor;

        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                            juce::AudioChannelSet::stereo()))
                   && processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                                   juce::AudioChannelSet::mono()))
                   && ! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                                      juce::AudioChannelSet::stereo())),
               "stereo and mono layouts are supported, mismatched widths are not");
    }

    return report();
}
