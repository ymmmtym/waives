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

    void setParameterValue (MyFirstMultibandReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandReverbAudioProcessor& processor,
                  int numChannels = 2,
                  int preparedBlockSize = blockSize)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, preparedBlockSize);
        processor.prepareToPlay (sampleRate, preparedBlockSize);
    }

    void processAll (MyFirstMultibandReverbAudioProcessor& processor,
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
                                       float amplitude = 0.5f, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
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

    // Wet level for one tone with a single band send open. The dry side is
    // removed (Mix 100 %) so the number only reflects the reverb return.
    double wetRmsFor (double frequency, float lowSend, float highSend)
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::size, 60.0f);
        setParameterValue (processor, ParamIDs::damping, 30.0f);
        setParameterValue (processor, ParamIDs::lowSend, lowSend);
        setParameterValue (processor, ParamIDs::midSend, 0.0f);
        setParameterValue (processor, ParamIDs::highSend, highSend);
        prepare (processor);

        auto buffer = makeSine (frequency, 1.5);
        processAll (processor, buffer);

        const auto quarter = buffer.getNumSamples() / 4;
        return rms (buffer, buffer.getNumSamples() - quarter, quarter);
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Mix is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        setParameterValue (processor, ParamIDs::lowSend, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::midSend, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::midSend, 100.0f);
        prepare (processor);

        auto warmup = makeSine (1000.0, 0.200);
        processAll (processor, warmup, true);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass crossfades to the unchanged input");
    }

    //--------------------------------------------------------------------------
    // Each send only reaches its own band.
    {
        const auto lowAtLowTone = wetRmsFor (150.0, 100.0f, 0.0f);
        const auto highAtLowTone = wetRmsFor (150.0, 0.0f, 100.0f);
        const auto highAtHighTone = wetRmsFor (6000.0, 0.0f, 100.0f);
        const auto lowAtHighTone = wetRmsFor (6000.0, 100.0f, 0.0f);

        check (lowAtLowTone > 1.0e-4 && highAtLowTone < lowAtLowTone * 0.1,
               "the low send reverberates a low tone and the high send does not");
        check (highAtHighTone > 1.0e-4 && lowAtHighTone < highAtHighTone * 0.1,
               "the high send reverberates a high tone and the low send does not");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::midSend, 100.0f);
        prepare (processor, 1);

        auto buffer = makeSine (1000.0, 0.500, 0.5f, 1);
        processAll (processor, buffer);

        check (isFinite (buffer) && rms (buffer, 0, buffer.getNumSamples()) > 1.0e-5,
               "a mono input still produces a finite reverb return");
    }

    //--------------------------------------------------------------------------
    // The host may hand over a longer block than prepareToPlay() promised.
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::highSend, 100.0f);
        prepare (processor, 2, 128);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 6000.0, sampleRate);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        check (isFinite (buffer) && rms (buffer, 0, buffer.getNumSamples()) > 1.0e-5,
               "a block longer than the prepared size is processed in bounded chunks");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so the kHz display must settle.
    {
        MyFirstMultibandReverbAudioProcessor processor;

        for (const auto* id : { ParamIDs::lowCrossover, ParamIDs::highCrossover })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 40.0f, 250.0f, 999.4f, 999.5f, 4000.0f, 16000.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);
                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstMultibandReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowCrossover, 500.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 6000.0f);
        setParameterValue (processor, ParamIDs::size, 80.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandReverbAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (approxEqual (restored.getValueTreeState().getRawParameterValue (ParamIDs::lowCrossover)->load(), 500.0f, 0.5f)
                   && approxEqual (restored.getValueTreeState().getRawParameterValue (ParamIDs::highCrossover)->load(), 6000.0f, 0.5f)
                   && approxEqual (restored.getValueTreeState().getRawParameterValue (ParamIDs::size)->load(), 80.0f, 0.05f),
               "state is saved and restored");
    }

    return report();
}
