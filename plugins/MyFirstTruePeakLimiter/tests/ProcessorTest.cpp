// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTruePeakLimiterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTruePeakLimiterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTruePeakLimiterAudioProcessor& processor,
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

    float peak (const juce::AudioBuffer<float>& buffer, int channel, int start = 0)
    {
        float result = 0.0f;

        for (int i = start; i < buffer.getNumSamples(); ++i)
            result = juce::jmax (result, std::abs (buffer.getSample (channel, i)));

        return result;
    }

    // 4x oversampled peak, i.e. what a true-peak meter would report.
    float truePeak (const juce::AudioBuffer<float>& buffer, int channel)
    {
        juce::dsp::Oversampling<float> oversampling (
            1, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        oversampling.initProcessing ((size_t) buffer.getNumSamples());

        juce::AudioBuffer<float> mono (1, buffer.getNumSamples());
        mono.copyFrom (0, 0, buffer, channel, 0, buffer.getNumSamples());

        juce::dsp::AudioBlock<float> block (mono);
        auto upsampled = oversampling.processSamplesUp (block);

        float result = 0.0f;

        for (size_t i = 0; i < upsampled.getNumSamples(); ++i)
            result = juce::jmax (result, std::abs (upsampled.getSample (0, i)));

        return result;
    }

    bool matchesDelayedInput (const juce::AudioBuffer<float>& output,
                              const juce::AudioBuffer<float>& input,
                              int delaySamples,
                              float tolerance)
    {
        if (output.getNumChannels() != input.getNumChannels()
            || output.getNumSamples() != input.getNumSamples())
            return false;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
        {
            for (int i = delaySamples; i < output.getNumSamples(); ++i)
            {
                if (! std::isfinite (output.getSample (channel, i)))
                    return false;

                if (std::abs (output.getSample (channel, i)
                              - input.getSample (channel, i - delaySamples)) > tolerance)
                    return false;
            }
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // Latency: the reported latency is the oversampler's latency plus the
    // lookahead, and the host is told the same number.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        prepare (processor);

        const auto latency = processor.getReportedLatencySamples();
        check (latency >= 240, "5 ms lookahead is included in the reported latency");
        check (latency == processor.getLatencySamples(), "the host gets the reported latency");

        setParameterValue (processor, ParamIDs::lookahead, 10.0f);
        prepare (processor);
        check (processor.getReportedLatencySamples() == latency + 240,
               "10 ms lookahead adds 240 samples at 48 kHz");
    }

    //==========================================================================
    // Ceiling: a 0 dBFS sine cannot leave above the ceiling, either at sample
    // rate or at 4x (intersample peaks).
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);
        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto ceiling = juce::Decibels::decibelsToGain (-6.0f);
        const auto samplePeak = juce::jmax (peak (buffer, 0), peak (buffer, 1));
        const auto intersamplePeak = juce::jmax (truePeak (buffer, 0), truePeak (buffer, 1));

        check (samplePeak <= ceiling * 1.001f, "sample peak stays under the ceiling");
        check (intersamplePeak <= ceiling * 1.01f, "true peak stays under the ceiling");
        check (processor.getGainReductionDb() > 0.0f, "the limiter reports gain reduction");
        check (processor.getGainReductionDb() <= 0.0f, "reading the meter clears it");
    }

    //==========================================================================
    // Below the ceiling the signal only gets the reported delay, so the plugin
    // does not colour quiet material.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ceiling, -1.0f);
        prepare (processor);

        auto input = makeSine (997.0, 1.0, 0.25f);
        auto output = input;
        processAll (processor, output);

        const auto latency = processor.getReportedLatencySamples();
        check (matchesDelayedInput (output, input, latency, 0.01f),
               "material below the ceiling passes through delayed by the latency");
    }

    //==========================================================================
    // Bypass and MIX 0 % both come from the same delayed dry path, so the track
    // never shifts against the rest of the session.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto input = makeSine (440.0, 0.5, 0.8f);
        auto output = input;
        processAll (processor, output, true);

        check (matchesDelayedInput (output, input, processor.getReportedLatencySamples(), 1.0e-5f),
               "host bypass is the input delayed by the reported latency");
    }

    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto input = makeSine (440.0, 0.5, 0.8f);
        auto output = input;
        processAll (processor, output);

        check (matchesDelayedInput (output, input, processor.getReportedLatencySamples(), 1.0e-5f),
               "MIX 0 % is the delayed dry input");
    }

    //==========================================================================
    // The host can pass a block longer than the one announced in
    // prepareToPlay(); the plugin chunks it and still enforces the ceiling.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ceiling, -3.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize * 4);
        fillWithSine (buffer, 997.0, sampleRate);
        buffer.applyGain (1.0f);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        const auto ceiling = juce::Decibels::decibelsToGain (-3.0f);
        check (juce::jmax (peak (buffer, 0), peak (buffer, 1)) <= ceiling * 1.001f,
               "a block larger than the prepared size is still limited");
    }

    //==========================================================================
    // Mono is supported and uses the same linked detector.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 997.0, sampleRate);
        buffer.applyGain (1.0f);

        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 1, start, length);
            processor.processBlock (view, midi);
        }

        check (peak (buffer, 0) <= juce::Decibels::decibelsToGain (-6.0f) * 1.001f,
               "mono input is limited to the ceiling");
    }

    //==========================================================================
    // State round-trips through the APVTS.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ceiling, -3.0f);
        setParameterValue (processor, ParamIDs::release, 250.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTruePeakLimiterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::ceiling)->load()
                         - (-3.0f)) < 0.01f,
               "the ceiling is restored");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::release)->load()
                         - 250.0f) < 0.1f,
               "the release is restored");
    }

    //==========================================================================
    // The editor can be created and destroyed without a host.
    {
        MyFirstTruePeakLimiterAudioProcessor processor;
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr, "the editor is created");
    }

    return report();
}
