// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstLowCutAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLowCutAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstLowCutAudioProcessor& processor,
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

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;
        const auto* samples = buffer.getReadPointer (channel);

        for (int i = 0; i < length; ++i)
            sum += (double) samples[start + i] * (double) samples[start + i];

        return std::sqrt (sum / (double) length);
    }

    float maxDifference (const juce::AudioBuffer<float>& a,
                         const juce::AudioBuffer<float>& b,
                         int start, int length)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = start; i < start + length; ++i)
                peak = juce::jmax (peak, std::abs (a.getSample (channel, i)
                                                   - b.getSample (channel, i)));

        return peak;
    }

    constexpr int tailSamples = (int) (0.2 * sampleRate);
}

int main()
{
    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);
        setParameterValue (processor, ParamIDs::slope, 3.0f);

        juce::AudioBuffer<float> buffer (2, (int) (0.5 * sampleRate));
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, 0.5f);

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() - tailSamples;

        check (rms (buffer, 0, start, tailSamples) < 1.0e-4,
               "a constant input (DC) is removed");
    }

    for (const auto slope : { 0.0f, 3.0f })
    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);
        setParameterValue (processor, ParamIDs::slope, slope);

        auto buffer = makeSine (1000.0, 0.5);
        const auto dryRms = rms (buffer, 0, buffer.getNumSamples() - tailSamples, tailSamples);
        processAll (processor, buffer);

        const auto wetRms = rms (buffer, 0, buffer.getNumSamples() - tailSamples, tailSamples);
        const auto ratio = wetRms / dryRms;

        check (ratio > 0.99 && ratio < 1.01,
               slope < 1.0f ? "1 kHz passes at 12 dB/oct"
                            : "1 kHz passes at 48 dB/oct");
    }

    {
        auto measure = [] (float slope)
        {
            MyFirstLowCutAudioProcessor processor;
            prepare (processor);
            setParameterValue (processor, ParamIDs::frequency, 80.0f);
            setParameterValue (processor, ParamIDs::slope, slope);

            auto buffer = makeSine (40.0, 0.6);
            processAll (processor, buffer);

            return rms (buffer, 0, buffer.getNumSamples() - tailSamples, tailSamples);
        };

        const auto gentle = measure (0.0f);
        const auto steep = measure (3.0f);

        check (steep < 0.02, "48 dB/oct removes 40 Hz almost completely");
        check (gentle > steep * 8.0f, "48 dB/oct cuts far more than 12 dB/oct at 40 Hz");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);
        setParameterValue (processor, ParamIDs::slope, 3.0f);
        setParameterValue (processor, ParamIDs::monitor, 1.0f);

        auto low = makeSine (40.0, 0.6);
        processAll (processor, low);
        const auto lowRms = rms (low, 0, low.getNumSamples() - tailSamples, tailSamples);

        auto high = makeSine (1000.0, 0.6);
        processAll (processor, high);
        const auto highRms = rms (high, 0, high.getNumSamples() - tailSamples, tailSamples);

        check (lowRms > 0.15, "the removed-band monitor plays the low band");
        check (highRms < 0.02, "the removed-band monitor rejects the high band");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto buffer = makeSine (1000.0, 0.25);
        auto expected = buffer;
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() - tailSamples;
        check (maxDifference (expected, buffer, start, tailSamples) < 1.0e-7f,
               "bypass parameter leaves the input untouched");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);

        auto buffer = makeSine (1000.0, 0.25);
        auto expected = buffer;
        processAll (processor, buffer, true);

        const auto start = buffer.getNumSamples() - tailSamples;
        check (maxDifference (expected, buffer, start, tailSamples) < 1.0e-7f,
               "host bypass leaves the input untouched");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 120.0f);
        setParameterValue (processor, ParamIDs::slope, 2.0f);
        setParameterValue (processor, ParamIDs::resonance, 120.0f);
        setParameterValue (processor, ParamIDs::monitor, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstLowCutAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        check (std::abs (apvts.getRawParameterValue (ParamIDs::frequency)->load() - 120.0f) < 0.5f,
               "frequency survives save and restore");
        check ((int) apvts.getRawParameterValue (ParamIDs::slope)->load() == 2,
               "slope survives save and restore");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::monitor)->load() - 1.0f) < 0.5f,
               "monitor survives save and restore");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 20.0f);
        setParameterValue (processor, ParamIDs::slope, 3.0f);
        setParameterValue (processor, ParamIDs::resonance, 150.0f);

        auto buffer = makeSine (440.0, 0.3);

        // Switching the slope while audio runs must not leave a stale stage
        // ringing or an infinite value behind.
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> first (buffer.getArrayOfWritePointers(), 2, 0, blockSize);
        processor.processBlock (first, midi);
        setParameterValue (processor, ParamIDs::slope, 0.0f);
        processAll (processor, buffer);

        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "extreme settings and slope changes stay finite");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor, 1);
        setParameterValue (processor, ParamIDs::frequency, 100.0f);

        juce::AudioBuffer<float> buffer (1, (int) (0.25 * sampleRate));
        fillWithSine (buffer, 440.0, sampleRate);
        processAll (processor, buffer);

        // A 440 Hz tone that starts mid-air overshoots the filter once; the
        // point of this check is that nothing runs away or turns into a NaN.
        check (buffer.getMagnitude (0, 0, buffer.getNumSamples()) < 2.0f,
               "mono processing stays bounded");
    }

    {
        MyFirstLowCutAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 80.0f);

        auto buffer = makeSine (440.0, 0.25);
        buffer.clear (1, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        check (buffer.getMagnitude (1, 0, buffer.getNumSamples()) < 1.0e-6f,
               "a silent channel stays silent");
    }

    return report();
}
