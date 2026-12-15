// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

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

    void setParameterValue (MyFirstNotchFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstNotchFilterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstNotchFilterAudioProcessor& processor,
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
}

int main()
{
    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::q, 4.0f);

        auto buffer = makeSine (1000.0, 0.5);
        processAll (processor, buffer);

        const auto tailLength = (int) (0.2 * sampleRate);
        const auto tailStart = buffer.getNumSamples() - tailLength;

        check (rms (buffer, 0, tailStart, tailLength) < 0.01,
               "the notch removes its centre frequency");
    }

    for (const auto frequency : { 100.0, 10000.0 })
    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::q, 4.0f);

        auto buffer = makeSine (frequency, 0.5);
        processAll (processor, buffer);

        const auto tailLength = (int) (0.2 * sampleRate);
        const auto tailStart = buffer.getNumSamples() - tailLength;

        check (rms (buffer, 0, tailStart, tailLength) > 0.3,
               frequency < 1000.0 ? "the notch passes low frequencies"
                                  : "the notch passes high frequencies");
    }

    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::depth, 0.0f);

        auto buffer = makeSine (1000.0, 0.25);
        auto expected = buffer;
        processAll (processor, buffer);

        const auto tailLength = (int) (0.2 * sampleRate);
        const auto tailStart = buffer.getNumSamples() - tailLength;

        check (maxDifference (expected, buffer, tailStart, tailLength) < 1.0e-7f,
               "depth 0 is bit-exact");
    }

    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto buffer = makeSine (1000.0, 0.25);
        auto expected = buffer;
        processAll (processor, buffer);

        const auto tailLength = (int) (0.2 * sampleRate);
        const auto tailStart = buffer.getNumSamples() - tailLength;

        check (maxDifference (expected, buffer, tailStart, tailLength) < 1.0e-7f,
               "bypass parameter leaves the input untouched");
    }

    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25);
        auto expected = buffer;
        processAll (processor, buffer, true);

        const auto tailLength = (int) (0.2 * sampleRate);
        const auto tailStart = buffer.getNumSamples() - tailLength;

        check (maxDifference (expected, buffer, tailStart, tailLength) < 1.0e-7f,
               "host bypass leaves the input untouched");
    }

    for (const auto& settings : { std::pair<float, float> { 20.0f, 20.0f },
                                  std::pair<float, float> { 20000.0f, 0.1f } })
    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, settings.first);
        setParameterValue (processor, ParamIDs::q, settings.second);

        auto buffer = makeSine (440.0, 0.25);
        processAll (processor, buffer);

        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "extreme frequency and Q settings stay finite");
    }

    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);

        auto buffer = makeSine (1000.0, 0.25);
        buffer.clear (1, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        check (buffer.getMagnitude (1, 0, buffer.getNumSamples()) < 1.0e-6f,
               "a silent channel stays silent");
    }

    {
        MyFirstNotchFilterAudioProcessor processor;
        prepare (processor, 1);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);

        juce::AudioBuffer<float> buffer (1, (int) (0.25 * sampleRate));
        fillWithSine (buffer, 1000.0, sampleRate);
        processAll (processor, buffer);

        bool finite = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            finite = finite && std::isfinite (buffer.getSample (0, i));

        check (finite, "mono processing stays finite");
    }

    return report();
}
