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

    void setParameterValue (MyFirstCrossfeedAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCrossfeedAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCrossfeedAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double seconds, float amplitude)
    {
        auto buffer = makeSine (frequency, seconds, amplitude);
        buffer.clear (1, 0, buffer.getNumSamples());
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

    // The second half of the buffer: past the envelope's start-up transient.
    int steadyStart (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }
    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    // The bypass crossfade takes 20 ms, so the first block is not comparable.
    bool buffersMatchFrom (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int startSample,
                           float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = startSample; i < a.getNumSamples(); ++i)
            {
                const auto valueA = a.getSample (channel, i);
                const auto valueB = b.getSample (channel, i);

                if (! std::isfinite (valueA) || ! std::isfinite (valueB))
                    return false;

                if (std::abs (valueA - valueB) > tolerance)
                    return false;
            }

        return true;
    }

    // A left-only signal has nothing to fold into the left output, so its level
    // must drop by exactly the 1 / (1 + amount) normalisation.
    void setCrossfeed (MyFirstCrossfeedAudioProcessor& processor, float amountPercent)
    {
        setParameterValue (processor, ParamIDs::amount, amountPercent);
        setParameterValue (processor, ParamIDs::cutoff, 700.0f);
        setParameterValue (processor, ParamIDs::delay, 0.3f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }

    double rightChannelRmsDb (double frequency)
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 50.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (frequency, 1.0, 0.5f);
        processAll (processor, buffer);

        return rmsDb (buffer, 1, steadyStart (buffer), steadyLength (buffer));
    }
}

int main()
{
    //==========================================================================
    // Amount at 0 % must be a bit-exact passthrough: the crossfed copy is
    // multiplied by zero and the normalisation is exactly 1.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 0.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "0 % amount leaves the signal untouched");
    }

    //==========================================================================
    // The bypass parameter and the host bypass both have to be transparent.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 50.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter is transparent");
    }

    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 50.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatchFrom (buffer, reference, 2048),
               "processBlockBypassed() is transparent once the crossfade has run");
    }

    //==========================================================================
    // 50 % on a left-only signal: the right channel now carries the folded
    // copy, and the left channel drops by 20 * log10 (1 / 1.5) = -3.52 dB.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 50.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (200.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = steadyLength (buffer);

        check (rmsDb (buffer, 1, start, length) > -30.0,
               "low frequencies reach the opposite channel");

        const auto change = rmsDb (buffer, 0, start, length)
                            - rmsDb (reference, 0, start, length);

        check (std::abs (change + 3.52) < 0.5,
               "the direct path is normalised by 1 / (1 + amount)");
    }

    //==========================================================================
    // The crossfed path is low-passed, so 8 kHz must leak far less than 200 Hz.
    {
        const auto lowFrequency = rightChannelRmsDb (200.0);
        const auto highFrequency = rightChannelRmsDb (8000.0);

        check (highFrequency < lowFrequency - 20.0,
               "the crossfed path is low-passed: 8 kHz leaks 20 dB less than 200 Hz");
    }

    //==========================================================================
    // Identical channels stay identical: the processing is symmetric.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 60.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        juce::AudioBuffer<float> left (1, buffer.getNumSamples());
        juce::AudioBuffer<float> right (1, buffer.getNumSamples());
        left.copyFrom (0, 0, buffer, 0, 0, buffer.getNumSamples());
        right.copyFrom (0, 0, buffer, 1, 0, buffer.getNumSamples());

        check (buffersMatch (left, right),
               "identical channels stay identical after crossfeed");

        const auto change = rmsDb (buffer, 0, steadyStart (buffer), steadyLength (buffer))
                            - rmsDb (reference, 0, steadyStart (buffer), steadyLength (reference));

        check (std::abs (change) < 3.0,
               "mono content keeps a sensible level instead of gaining 6 dB");
    }

    //==========================================================================
    // A mono buffer has no second channel to fold in, so it is left alone.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 50.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a mono buffer passes through untouched");
    }

    //==========================================================================
    // Silence in, silence out.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 80.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();

        processAll (processor, buffer);

        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 1.0e-9f,
               "silence stays silent");
    }

    //==========================================================================
    // The parameters have to survive a session save.
    {
        MyFirstCrossfeedAudioProcessor processor;
        setCrossfeed (processor, 70.0f);
        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCrossfeedAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto amount = restored.getValueTreeState()
                                .getRawParameterValue (ParamIDs::amount)->load();

        check (std::abs (amount - 70.0f) < 0.01f, "the amount survives a state round trip");
    }

    return report();
}
