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

    void setParameterValue (MyFirstWavefolderAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstWavefolderAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstWavefolderAudioProcessor& processor,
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

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
            buffer.applyGain (amplitude);

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    float peak (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        float maximum = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
                maximum = juce::jmax (maximum,
                                      std::abs (buffer.getSample (channel, start + i)));

        return maximum;
    }

    double mean (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
            sum += (double) buffer.getSample (channel, start + i);

        return sum / (double) length;
    }

    int countZeroCrossings (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int crossings = 0;
        float previous = buffer.getSample (channel, 0);

        for (int i = 1; i < buffer.getNumSamples(); ++i)
        {
            const auto current = buffer.getSample (channel, i);

            if ((previous < 0.0f && current >= 0.0f) || (previous >= 0.0f && current < 0.0f))
                ++crossings;

            previous = current;
        }

        return crossings;
    }
}

int main()
{
    //==========================================================================
    // The fold curve itself: period 4, unity slope at the origin, ±1 peaks.
    {
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (0.0f), 0.0f),
               "fold(0) is 0");
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (0.5f), 0.5f),
               "fold is linear inside the first shoulder");
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (1.0f), 1.0f),
               "fold(1) reaches the peak");
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (2.0f), 0.0f),
               "fold(2) folds back to 0");
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (3.0f), -1.0f),
               "fold(3) reaches the negative peak");
        check (approxEqual (MyFirstWavefolderAudioProcessor::foldShape (-1.0f), -1.0f),
               "fold is odd-symmetric");

        bool periodic = true;
        bool bounded = true;

        for (float x = -6.0f; x <= 6.0f; x += 0.013f)
        {
            const auto value = MyFirstWavefolderAudioProcessor::foldShape (x);

            if (std::abs (value - MyFirstWavefolderAudioProcessor::foldShape (x + 4.0f)) > 1.0e-5f)
                periodic = false;

            if (std::abs (value) > 1.0f + 1.0e-5f)
                bounded = false;
        }

        check (periodic, "fold is periodic with period 4");
        check (bounded, "fold output never leaves [-1, 1]");
    }

    //==========================================================================
    // The ADAA antiderivative must actually differentiate back to the curve.
    {
        bool matches = true;
        constexpr float h = 1.0e-3f;

        for (float x : { -1.3f, 0.4f, 1.2f, 2.7f, 3.6f })
        {
            const auto derivative = (MyFirstWavefolderAudioProcessor::foldAntiderivative (x + h)
                                         - MyFirstWavefolderAudioProcessor::foldAntiderivative (x - h))
                                    / (2.0f * h);

            if (std::abs (derivative - MyFirstWavefolderAudioProcessor::foldShape (x)) > 2.0e-3f)
                matches = false;
        }

        check (matches, "foldAntiderivative differentiates back to foldShape");
    }

    //==========================================================================
    // Mix 0 % has to be a true identity, not merely close.
    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::bias, 60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // The parameter bypass and the host bypass both return the dry signal.
    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::bias, -40.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (330.0, 0.4);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "bypass parameter returns the dry signal");
    }

    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto warmup = makeSine (330.0, 0.3);
        processAll (processor, warmup, true);

        auto buffer = makeSine (330.0, 0.3);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "processBlockBypassed returns the dry signal");
    }

    //==========================================================================
    // Below the first shoulder the fold is linear, so a quiet sine survives.
    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::bias, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto warmup = makeSine (100.0, 0.2, 0.2f);
        processAll (processor, warmup);

        auto buffer = makeSine (100.0, 0.4, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.01f),
               "a quiet signal passes through the fold nearly unchanged");
    }

    //==========================================================================
    // Drive must fold the waveform: more zero crossings, still bounded.
    {
        MyFirstWavefolderAudioProcessor linear;
        setParameterValue (linear, ParamIDs::drive, 0.0f);
        setParameterValue (linear, ParamIDs::mix, 100.0f);
        prepare (linear);

        auto linearBuffer = makeSine (100.0, 0.6, 0.5f);
        processAll (linear, linearBuffer);
        const auto linearCrossings = countZeroCrossings (linearBuffer, 0);

        MyFirstWavefolderAudioProcessor folded;
        setParameterValue (folded, ParamIDs::drive, 18.0f);
        setParameterValue (folded, ParamIDs::bias, 0.0f);
        setParameterValue (folded, ParamIDs::mix, 100.0f);
        prepare (folded);

        auto foldedBuffer = makeSine (100.0, 0.6, 0.5f);
        processAll (folded, foldedBuffer);
        const auto foldedCrossings = countZeroCrossings (foldedBuffer, 0);

        check (foldedCrossings > linearCrossings * 3 / 2,
               "drive folds the sine and adds zero crossings");

        // The symmetric fold is bounded by ±1; the DC blocker is not in play
        // here because an odd-symmetric fold has no offset.
        const auto tailStart = foldedBuffer.getNumSamples() / 2;
        check (peak (foldedBuffer, tailStart, foldedBuffer.getNumSamples() - tailStart) <= 1.005f,
               "the folded output stays bounded");
    }

    //==========================================================================
    // An asymmetric fold produces DC; the blocker has to remove it.
    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 6.0f);
        setParameterValue (processor, ParamIDs::bias, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 1.2, 0.3f);
        processAll (processor, buffer);

        const auto tailStart = buffer.getNumSamples() / 2;
        const auto offset = mean (buffer, 0, tailStart, buffer.getNumSamples() - tailStart);

        check (std::abs (offset) < 2.0e-3, "the DC blocker removes the asymmetric offset");
    }

    //==========================================================================
    // Silence in, silence out, even at the most extreme settings.
    {
        MyFirstWavefolderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 30.0f);
        setParameterValue (processor, ParamIDs::bias, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.5));
        buffer.clear();

        processAll (processor, buffer);

        const auto tailStart = buffer.getNumSamples() - (int) (sampleRate * 0.2);
        check (peak (buffer, tailStart, buffer.getNumSamples() - tailStart) < 1.0e-4f,
               "silence stays silent at extreme settings");
    }

    //==========================================================================
    // The output trim has to be a plain gain on the wet path.
    {
        const auto measure = [] (float outputDb)
        {
            MyFirstWavefolderAudioProcessor processor;
            setParameterValue (processor, ParamIDs::drive, 12.0f);
            setParameterValue (processor, ParamIDs::bias, 20.0f);
            setParameterValue (processor, ParamIDs::output, outputDb);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            prepare (processor);

            auto buffer = makeSine (100.0, 0.5, 0.4f);
            processAll (processor, buffer);

            const auto tailStart = buffer.getNumSamples() / 2;
            return rms (buffer, 0, tailStart, buffer.getNumSamples() - tailStart);
        };

        const auto unity = measure (0.0f);
        const auto minusSix = measure (-6.0f);

        const auto ratioDb = juce::Decibels::gainToDecibels (minusSix / juce::jmax (1.0e-12, unity));

        check (std::abs (ratioDb + 6.0) < 0.1, "output trim applies the requested gain");
    }

    //==========================================================================
    // Layout support and state round-trip.
    {
        MyFirstWavefolderAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::create5point1(),
                               juce::AudioChannelSet::create5point1())),
               "surround layouts are rejected");
    }

    {
        MyFirstWavefolderAudioProcessor source;
        setParameterValue (source, ParamIDs::drive, 12.3f);
        setParameterValue (source, ParamIDs::bias, -42.0f);
        setParameterValue (source, ParamIDs::output, -3.5f);
        setParameterValue (source, ParamIDs::mix, 75.0f);
        setParameterValue (source, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstWavefolderAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto valueOf = [] (MyFirstWavefolderAudioProcessor& processor, const char* id)
        {
            return processor.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (approxEqual (valueOf (restored, ParamIDs::drive), 12.3f, 1.0e-3f)
                   && approxEqual (valueOf (restored, ParamIDs::bias), -42.0f, 1.0e-3f)
                   && approxEqual (valueOf (restored, ParamIDs::output), -3.5f, 1.0e-3f)
                   && approxEqual (valueOf (restored, ParamIDs::mix), 75.0f, 1.0e-3f)
                   && valueOf (restored, ParamIDs::bypass) > 0.5f,
               "state saves and restores every parameter");
    }

    return report();
}
