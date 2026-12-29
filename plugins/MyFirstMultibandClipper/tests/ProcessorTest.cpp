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

    void setParameterValue (MyFirstMultibandClipperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandClipperAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandClipperAudioProcessor& processor,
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

    // Peak of a region, which is what a ceiling is meant to bound.
    float peakIn (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    float steadyPeak (const juce::AudioBuffer<float>& buffer)
    {
        const auto start = buffer.getNumSamples() / 2;
        return peakIn (buffer, start, buffer.getNumSamples() - start);
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    float ceilingGain (float db)
    {
        return juce::Decibels::decibelsToGain (db);
    }
}

int main()
{
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.3));
        buffer.clear();
        processAll (processor, buffer);

        check (allFinite (buffer), "silence in stays finite");
        check (peakIn (buffer, 0, buffer.getNumSamples()) == 0.0f, "silence in stays silent");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        // Every ceiling at 0 dB means "no clipping", so the three bands must
        // sum back to the input.
        setParameterValue (processor, ParamIDs::lowCeiling, 0.0f);
        setParameterValue (processor, ParamIDs::midCeiling, 0.0f);
        setParameterValue (processor, ParamIDs::highCeiling, 0.0f);

        const auto input = makeSine (100.0, 0.5, 0.4f);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-5f),
               "all ceilings off passes the dry signal through");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        const auto input = makeSine (100.0, 0.4, 0.8f);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-6f), "mix at 0 % is a dry passthrough");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -12.0f);
        setParameterValue (processor, ParamIDs::output, 9.0f);

        const auto input = makeSine (100.0, 0.4, 0.8f);
        auto output = input;
        processAll (processor, output, true);

        check (buffersMatch (input, output, 1.0e-6f),
               "host bypass passes the dry signal even with a ceiling and trim set");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -6.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        auto buffer = makeSine (100.0, 0.6, 0.9f);
        processAll (processor, buffer);

        const auto peak = steadyPeak (buffer);
        const auto ceiling = ceilingGain (-6.0f);

        check (peak <= ceiling + 1.0e-3f, "a -6 dB low ceiling bounds the low tone peak");
        check (peak > 0.45f, "the clipped low tone still reaches the ceiling (no collapse)");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        // Ceiling 6 dB above the tone, so nothing should be shaped.
        setParameterValue (processor, ParamIDs::lowCeiling, -1.5f);

        auto buffer = makeSine (100.0, 0.6, 0.3f);
        processAll (processor, buffer);

        check (juce::approximatelyEqual (steadyPeak (buffer), 0.3f)
                   || std::abs (steadyPeak (buffer) - 0.3f) < 1.0e-3f,
               "a ceiling above the tone level leaves the tone alone");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::highCeiling, -12.0f);

        auto buffer = makeSine (8000.0, 0.6, 0.9f);
        processAll (processor, buffer);

        const auto peak = steadyPeak (buffer);

        check (peak <= ceilingGain (-12.0f) + 1.0e-3f,
               "a high-band ceiling bounds an 8 kHz tone");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -6.0f);
        setParameterValue (processor, ParamIDs::highCeiling, -12.0f);

        auto buffer = makeSine (100.0, 0.6, 0.9f);
        processAll (processor, buffer);

        // The high ceiling must not touch a tone that lives in the low band.
        check (steadyPeak (buffer) <= ceilingGain (-6.0f) + 1.0e-3f,
               "the high ceiling does not clamp a low-band tone");
        check (steadyPeak (buffer) > 0.4f, "the low band still plays at its own ceiling");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, 0.0f);
        setParameterValue (processor, ParamIDs::midCeiling, 0.0f);
        setParameterValue (processor, ParamIDs::highCeiling, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);

        auto buffer = makeSine (100.0, 0.5, 0.4f);
        processAll (processor, buffer);

        check (std::abs (steadyPeak (buffer) - 0.4f * ceilingGain (-6.0f)) < 2.0e-3f,
               "output trim scales the wet path");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);

        auto buffer = makeSine (100.0, 0.5, 4.0f);
        processAll (processor, buffer);

        check (allFinite (buffer), "a hot input stays finite");
        check (steadyPeak (buffer) <= ceilingGain (-6.0f) + 1.0e-3f,
               "a hard knee still bounds a hot input");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor, 1);

        setParameterValue (processor, ParamIDs::lowCeiling, -3.0f);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.4));
        fillWithSine (buffer, 100.0, sampleRate);
        buffer.applyGain (0.8f);
        processAll (processor, buffer);

        check (allFinite (buffer), "a mono layout renders");
        check (steadyPeak (buffer) <= ceilingGain (-3.0f) + 1.0e-3f,
               "a mono low tone is bounded by its ceiling");
    }

    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCeiling, -18.0f);
        setParameterValue (processor, ParamIDs::midCeiling, -18.0f);
        setParameterValue (processor, ParamIDs::highCeiling, -18.0f);
        setParameterValue (processor, ParamIDs::knee, 12.0f);
        setParameterValue (processor, ParamIDs::output, 18.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.4));
        fillWithSine (buffer);
        buffer.applyGain (2.5f);
        processAll (processor, buffer);

        check (allFinite (buffer), "extreme settings stay finite");
        check (peakIn (buffer, 0, buffer.getNumSamples()) <= 8.0f,
               "extreme settings stay in a sane range");
    }

    return report();
}
