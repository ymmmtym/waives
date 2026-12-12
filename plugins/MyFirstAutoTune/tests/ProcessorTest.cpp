// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <memory>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstAutoTuneAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoTuneAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoTuneAudioProcessor& processor,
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

    // Peak-bin frequency estimate with a Hann window and parabolic
    // interpolation, so the granular crossfade's amplitude ripple cannot move
    // the reading the way zero-crossing counting would.
    double estimateFrequency (const float* data, int numSamples)
    {
        constexpr int order = 13;
        constexpr int size = 1 << order;

        juce::dsp::FFT fft (order);
        std::vector<float> spectrum ((size_t) size * 2, 0.0f);

        const auto count = juce::jmin (numSamples, size);

        for (int i = 0; i < count; ++i)
        {
            const auto window = 0.5f - 0.5f * (float) std::cos (
                2.0 * juce::MathConstants<double>::pi * (double) i / (double) (count - 1));
            spectrum[(size_t) i] = data[i] * window;
        }

        fft.performFrequencyOnlyForwardTransform (spectrum.data());

        int peak = 1;

        for (int bin = 2; bin < size / 2; ++bin)
            if (spectrum[(size_t) bin] > spectrum[(size_t) peak])
                peak = bin;

        const auto previous = spectrum[(size_t) (peak - 1)];
        const auto current  = spectrum[(size_t) peak];
        const auto next     = spectrum[(size_t) (peak + 1)];
        const auto curvature = previous - 2.0f * current + next;

        auto offset = 0.0;

        if (std::abs (curvature) > 1.0e-12f)
            offset = 0.5 * (double) (previous - next) / (double) curvature;

        return ((double) peak + offset) * sampleRate / (double) size;
    }

    double tailFrequency (const juce::AudioBuffer<float>& buffer, double seconds = 0.35)
    {
        const auto length = (int) (sampleRate * seconds);
        const auto start = buffer.getNumSamples() - length;

        return estimateFrequency (buffer.getReadPointer (0, start), length);
    }

    // Copies the input delayed by the reported latency, which is what a
    // bypassed (or fully dry) output has to look like.
    juce::AudioBuffer<float> delayedCopy (const juce::AudioBuffer<float>& input, int delay)
    {
        juce::AudioBuffer<float> delayed (input.getNumChannels(), input.getNumSamples());
        delayed.clear();

        for (int channel = 0; channel < input.getNumChannels(); ++channel)
            delayed.copyFrom (channel, delay, input, channel, 0, input.getNumSamples() - delay);

        return delayed;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (0, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }
}

int main()
{
    //==========================================================================
    // The reported latency is half the shifter window: that is the average
    // delay of the two read taps and the fixed delay of the dry tap.
    {
        MyFirstAutoTuneAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == 960,
               "40 ms shifter window reports 20 ms of latency");
        check (std::abs (processor.getTailLengthSeconds() - 0.1) < 1.0e-9,
               "tail length covers the shifter window");
    }

    //==========================================================================
    // The tracker has to read the pitch of a clean tone.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.4);
        processAll (processor, buffer);

        const auto detected = processor.getDetectedFrequency();
        char message[128];
        std::snprintf (message, sizeof (message),
                       "the tracker reads 440 Hz (got %.2f Hz)", detected);

        check (std::abs (detected - 440.0) < 4.4, message);
    }

    //==========================================================================
    // 452 Hz is 47 cents sharp of A4, so chromatic correction at 100 % has to
    // land on 440 Hz.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::retune, 20.0f);
        setParameterValue (processor, ParamIDs::key, 0.0f);
        setParameterValue (processor, ParamIDs::scale, 0.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 1.5);
        processAll (processor, buffer);

        const auto frequency = tailFrequency (buffer);
        char message[128];
        std::snprintf (message, sizeof (message),
                       "a 47 cent sharp A4 is corrected to 440 Hz (got %.2f Hz)", frequency);

        check (std::abs (frequency - 440.0) < 3.0, message);
        check (processor.getAppliedCents() < -40.0f,
               "the reported correction is about -47 cents");
    }

    //==========================================================================
    // Amount 0 leaves the pitch where it was, and the dry path is delayed by
    // the reported latency so the host's compensation stays correct.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 1.0);
        const auto input = buffer;

        processAll (processor, buffer);

        const auto frequency = tailFrequency (buffer);
        char message[128];
        std::snprintf (message, sizeof (message),
                       "amount 0 leaves the pitch at 452 Hz (got %.2f Hz)", frequency);

        check (std::abs (frequency - 452.0) < 3.0, message);

        const auto expected = delayedCopy (input, processor.getLatencySamples());
        check (buffersMatch (buffer, expected, 1.0e-4f),
               "amount 0 is the input delayed by the reported latency");
    }

    //==========================================================================
    // Mix 0 is the same dry path even while the correction is running.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 1.0);
        const auto input = buffer;

        processAll (processor, buffer);

        const auto expected = delayedCopy (input, processor.getLatencySamples());
        check (buffersMatch (buffer, expected, 1.0e-4f),
               "mix 0 is the latency-matched dry signal");
    }

    //==========================================================================
    // Both bypass routes must be latency aligned and leave the pitch alone.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 0.8);
        const auto input = buffer;

        processAll (processor, buffer);

        const auto expected = delayedCopy (input, processor.getLatencySamples());
        check (buffersMatch (buffer, expected, 1.0e-4f),
               "the bypass parameter is the latency-matched dry signal");
    }

    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 0.8);
        const auto input = buffer;

        processAll (processor, buffer, true);

        const auto expected = delayedCopy (input, processor.getLatencySamples());
        check (buffersMatch (buffer, expected, 1.0e-4f),
               "processBlockBypassed is the latency-matched dry signal");
    }

    //==========================================================================
    // Output trim scales the processed signal.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto delta = rmsDb (buffer, start, length) - rmsDb (reference, start, length);

        char message[128];
        std::snprintf (message, sizeof (message),
                       "output trim removes 6 dB (got %.2f dB)", delta);

        check (std::abs (delta + 6.0) < 0.1, message);
    }

    //==========================================================================
    // Identical channels stay identical: the detector and the shifter both use
    // one linked state.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        auto buffer = makeSine (452.0, 0.8);
        processAll (processor, buffer);

        auto maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference < 1.0e-6f, "identical channels stay identical");
    }

    //==========================================================================
    // Silence must not produce NaN or gain.
    {
        MyFirstAutoTuneAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();

        processAll (processor, buffer);

        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 1.0e-9f,
               "silence stays silent");
        check (std::abs (processor.getDetectedFrequency()) < 1.0e-9,
               "silence has no pitch reading");
    }

    //==========================================================================
    // Scale snapping: chromatic rounds to the nearest semitone, C major skips
    // the notes that are not in the key.
    {
        check (std::abs (waives::autotune::quantiseNote (61.2, 0, 0) - 61.0) < 1.0e-9,
               "chromatic snapping keeps the nearest semitone");
        check (std::abs (waives::autotune::quantiseNote (61.2, 0, 1) - 62.0) < 1.0e-9,
               "C major moves C#4 up to D4");
        check (std::abs (waives::autotune::quantiseNote (61.2, 9, 2) - 62.0) < 1.0e-9,
               "A natural minor moves C#4 up to D4");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstAutoTuneAudioProcessor source;
        setParameterValue (source, ParamIDs::amount, 55.0f);
        setParameterValue (source, ParamIDs::retune, 120.0f);
        setParameterValue (source, ParamIDs::key, 9.0f);
        setParameterValue (source, ParamIDs::scale, 1.0f);
        setParameterValue (source, ParamIDs::mix, 75.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstAutoTuneAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& tree = restored.getValueTreeState();

        check (std::abs (tree.getRawParameterValue (ParamIDs::amount)->load() - 55.0f) < 0.01f,
               "amount survives a state round-trip");
        check (std::abs (tree.getRawParameterValue (ParamIDs::retune)->load() - 120.0f) < 0.5f,
               "retune survives a state round-trip");
        check ((int) std::lround (tree.getRawParameterValue (ParamIDs::key)->load()) == 9,
               "key survives a state round-trip");
        check ((int) std::lround (tree.getRawParameterValue (ParamIDs::scale)->load()) == 1,
               "scale survives a state round-trip");
        check (std::abs (tree.getRawParameterValue (ParamIDs::mix)->load() - 75.0f) < 0.01f,
               "mix survives a state round-trip");
        check (std::abs (tree.getRawParameterValue (ParamIDs::output)->load() + 3.0f) < 0.01f,
               "output survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value is stable, which the CLAP validator checks.
    {
        MyFirstAutoTuneAudioProcessor processor;
        auto& tree = processor.getValueTreeState();

        for (const auto* id : { ParamIDs::amount, ParamIDs::retune, ParamIDs::output })
        {
            auto* parameter = tree.getParameter (id);
            const auto original = parameter->getValue();
            const auto text = parameter->getText (original, 32);
            const auto parsed = parameter->getValueForText (text);

            check (std::abs (parsed - original) < 1.0e-4f,
                   (juce::String ("value/text round-trip for ") + id).toRawUTF8());
        }
    }

    //==========================================================================
    // The editor builds with the processor it belongs to.
    {
        MyFirstAutoTuneAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr, "the editor can be created");
    }

    return report();
}
