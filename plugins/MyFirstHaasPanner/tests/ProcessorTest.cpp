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

    void setParameterValue (MyFirstHaasPannerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstHaasPannerAudioProcessor& processor,
                  double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstHaasPannerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int channels, int numSamples)
    {
        juce::AudioBuffer<float> buffer (channels, numSamples);
        buffer.clear();

        for (int channel = 0; channel < channels; ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int best = 0;
        float bestValue = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = std::abs (buffer.getSample (channel, i));

            if (value > bestValue)
            {
                bestValue = value;
                best = i;
            }
        }

        return best;
    }

    float peakValue (const juce::AudioBuffer<float>& buffer, int channel)
    {
        float bestValue = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            bestValue = juce::jmax (bestValue, std::abs (buffer.getSample (channel, i)));

        return bestValue;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    // Impulse through a 10 ms delay: the delayed channel must peak exactly one
    // delay later, the other channel must pass untouched.
    void testDelayPlacement (double rate)
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 10.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::side, 1.0f);
        prepare (processor, rate);

        auto buffer = makeImpulse (2, (int) (rate * 0.05));
        processAll (processor, buffer);

        const auto expected = (int) std::lround (rate * 0.010);
        const auto label = " (" + juce::String (rate / 1000.0, 0) + " kHz)";

        check (peakIndex (buffer, 1) == expected,
               (juce::String ("delayed channel peaks at the delay length") + label).toRawUTF8());
        check (approxEqual (buffer.getSample (1, expected), 1.0f, 1.0e-6f),
               "delayed copy has unity gain");
        check (approxEqual (buffer.getSample (1, 0), 0.0f, 1.0e-6f),
               "delayed channel carries no dry signal at 100 % mix");
        check (approxEqual (buffer.getSample (0, 0), 1.0f, 1.0e-6f)
                   && approxEqual (buffer.getSample (0, expected), 0.0f, 1.0e-6f),
               "untouched channel passes the impulse at its original position");
    }

    void testLeftSideDelaysTheLeftChannel()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::side, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (2, 2048);
        processAll (processor, buffer);

        const auto expected = (int) std::lround (sampleRate * 0.005);

        check (peakIndex (buffer, 0) == expected && peakIndex (buffer, 1) == 0,
               "side = Left moves the cue to the left channel only");
    }

    void processRange (MyFirstHaasPannerAudioProcessor& processor,
                       juce::AudioBuffer<float>& buffer,
                       int start,
                       int length)
    {
        juce::MidiBuffer midi;

        for (int offset = 0; offset < length; offset += blockSize)
        {
            const auto chunk = juce::jmin (blockSize, length - offset);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start + offset, chunk);
            processor.processBlock (view, midi);
        }
    }

    void testSideChangeRamps()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::side, 0.0f);
        prepare (processor);

        MyFirstHaasPannerAudioProcessor reference;
        setParameterValue (reference, ParamIDs::delay, 12.0f);
        setParameterValue (reference, ParamIDs::mix, 100.0f);
        setParameterValue (reference, ParamIDs::side, 1.0f);
        prepare (reference);

        auto buffer = makeSine (200.0, 0.6);
        auto referenceBuffer = makeSine (200.0, 0.6);

        const auto flipAt = (int) (sampleRate * 0.3);
        const auto total  = buffer.getNumSamples();

        processRange (processor, buffer, 0, flipAt);
        setParameterValue (processor, ParamIDs::side, 1.0f);
        processRange (processor, buffer, flipAt, total - flipAt);
        processAll (reference, referenceBuffer);

        auto maxStep = 0.0f;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 1; i < total; ++i)
                maxStep = juce::jmax (maxStep, std::abs (buffer.getSample (channel, i)
                                                         - buffer.getSample (channel, i - 1)));

        // A hard switch jumps by the whole delayed signal; the 20 ms ramp keeps
        // the step close to the sine's own slope.
        check (maxStep < 0.05f, "changing the cued side ramps instead of clicking");

        const auto settledStart = total - (int) (sampleRate * 0.2);
        auto tailDelta = 0.0f;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = settledStart; i < total; ++i)
                tailDelta = juce::jmax (tailDelta, std::abs (buffer.getSample (channel, i)
                                                             - referenceBuffer.getSample (channel, i)));

        check (tailDelta < 1.0e-6f, "the ramp ends on the newly cued channel");
    }

    void testMixBlendsDryAndDelayed()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 10.0f);
        setParameterValue (processor, ParamIDs::mix, 50.0f);
        prepare (processor);

        auto buffer = makeImpulse (2, 2048);
        processAll (processor, buffer);

        const auto expected = (int) std::lround (sampleRate * 0.010);

        check (approxEqual (buffer.getSample (1, 0), 0.5f, 1.0e-6f),
               "50 % mix keeps half of the dry signal");
        check (approxEqual (buffer.getSample (1, expected), 0.5f, 1.0e-6f),
               "50 % mix adds half of the delayed signal");
    }

    void testZeroMixIsBitExact()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f), "0 % mix is bit-exact dry");
    }

    void testBypassPathsAreDry()
    {
        {
            MyFirstHaasPannerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::bypass, 1.0f);
            prepare (processor);

            auto buffer = makeSine (440.0, 0.2);
            auto reference = buffer;
            processAll (processor, buffer);

            check (buffersMatch (buffer, reference, 0.0f), "bypass parameter is bit-exact dry");
        }

        {
            MyFirstHaasPannerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            prepare (processor);

            // Let the 20 ms crossfade to dry finish before comparing.
            auto settling = makeSine (440.0, 0.2);
            processAll (processor, settling, true);

            auto buffer = makeSine (440.0, 0.2);
            auto reference = buffer;
            processAll (processor, buffer, true);

            check (buffersMatch (buffer, reference, 0.0f),
                   "host bypass fades to bit-exact dry");
        }
    }

    void testMonoInputPassesThrough()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, 1024);
        fillWithSine (buffer, 440.0, sampleRate);

        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "mono input passes through unchanged (no precedence cue possible)");
    }

    void testDelayChangeStaysStable()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 2.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        setParameterValue (processor, ParamIDs::delay, 30.0f);
        processAll (processor, buffer);

        check (isFinite (buffer), "sweeping the delay keeps the output finite");
        check (peakValue (buffer, 1) <= 1.0f + 1.0e-3f,
               "sweeping the delay does not overshoot unity");
    }

    void testLayouts()
    {
        MyFirstHaasPannerAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "stereo in / mono out is rejected");
    }

    void testStateRoundTrip()
    {
        MyFirstHaasPannerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 7.5f);
        setParameterValue (processor, ParamIDs::side, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 80.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstHaasPannerAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* delay = restored.getValueTreeState().getRawParameterValue (ParamIDs::delay);
        auto* mix   = restored.getValueTreeState().getRawParameterValue (ParamIDs::mix);

        check (approxEqual (delay->load(), 7.5f, 1.0e-4f) && approxEqual (mix->load(), 80.0f, 1.0e-4f),
               "delay and mix survive a state round trip");
    }
}

int main()
{
    testLayouts();
    testDelayPlacement (48000.0);
    testDelayPlacement (96000.0);
    testLeftSideDelaysTheLeftChannel();
    testSideChangeRamps();
    testMixBlendsDryAndDelayed();
    testZeroMixIsBitExact();
    testBypassPathsAreDry();
    testMonoInputPassesThrough();
    testDelayChangeStaysStable();
    testStateRoundTrip();

    return report();
}
