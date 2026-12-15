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

    void setParameterValue (MyFirstResonanceSuppressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstResonanceSuppressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstResonanceSuppressorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false,
                     int chunkSize = blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.3f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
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

        return 10.0 * std::log10 (sum / (double) length + 1.0e-20);
    }

    /** Both channels must be identical, so one number describes the file. */
    double steadyStateRmsDb (const juce::AudioBuffer<float>& buffer)
    {
        const auto window = juce::jmin (buffer.getNumSamples() / 3,
                                        (int) (0.25 * sampleRate));
        return rmsDb (buffer, 0, buffer.getNumSamples() - window, window);
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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

int main()
{
    {
        // 0 % must not touch the samples at all: the detector and both filter
        // banks are skipped, so the output is the input bit for bit.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 0.0f);

        auto buffer = makeSine (1000.0, 0.5);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "amount 0 % is a bit-exact passthrough");
        check (processor.getReductionDb() <= 0.0f, "amount 0 % reports no reduction");
    }

    {
        // The host bypass takes the same wet crossfade, so it must not shift
        // the signal in time or level.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);

        // Let the 20 ms crossfade to dry finish before comparing.
        auto warmup = makeSine (1000.0, 0.1);
        processAll (processor, warmup, true);

        auto buffer = makeSine (1000.0, 0.5);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "host bypass is a bit-exact passthrough");
    }

    {
        // A narrow tone sticks far above the spectral average, so the band it
        // lands in must be pulled down audibly.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::depth, 12.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 6.0f);

        auto buffer = makeSine (1000.0, 1.5);
        const auto beforeDb = steadyStateRmsDb (buffer);

        processAll (processor, buffer);

        const auto afterDb = steadyStateRmsDb (buffer);

        check (allFinite (buffer), "the cut keeps the signal finite");
        check (afterDb < beforeDb - 3.0, "a 1 kHz resonance is cut by more than 3 dB");
        check (processor.getReductionDb() > 1.0f, "the detector reports an engaged cut");
    }

    {
        // Depth is a ceiling per band, not a total: one band must never be cut
        // deeper than the knob says.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::depth, 3.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 0.0f);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        check (processor.getReductionDb() <= 3.05f, "depth caps a single band's cut");
        check (processor.getReductionDb() > 1.0f, "depth 3 dB still cuts a strong resonance");
    }

    {
        // Silence in, silence out: the logarithms in the detector must not
        // produce NaNs when every envelope sits at zero.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 100.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        buffer.clear();

        processAll (processor, buffer);

        check (allFinite (buffer), "silence stays finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) == 0.0f,
               "silence stays silent");
    }

    {
        // The control rate is 32 samples, so a different host block size must
        // not change the sound beyond rounding.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::depth, 12.0f);

        auto smallBlocks = makeSine (1000.0, 1.0);
        auto largeBlocks = smallBlocks;

        processAll (processor, smallBlocks, false, 64);
        processAll (processor, largeBlocks, false, blockSize);

        check (std::abs (steadyStateRmsDb (smallBlocks) - steadyStateRmsDb (largeBlocks)) < 0.5,
               "64 and 512 sample blocks land within 0.5 dB");
    }

    {
        // The detector runs on the mono sum, so identical channels must stay
        // identical: no image shift from the cut.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::amount, 100.0f);

        auto buffer = makeSine (1000.0, 0.75);
        processAll (processor, buffer);

        bool channelsMatch = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (buffer.getSample (0, i) != buffer.getSample (1, i))
                channelsMatch = false;

        check (channelsMatch, "both channels receive the same cut");
    }

    {
        // Mono is a supported layout and must not read the missing second
        // channel.
        MyFirstResonanceSuppressorAudioProcessor processor;
        prepare (processor, 1);
        setParameterValue (processor, ParamIDs::amount, 100.0f);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 1000.0, sampleRate);

        processAll (processor, buffer);

        check (allFinite (buffer), "mono stays finite");
        check (steadyStateRmsDb (buffer) < -6.0, "mono is processed, not passed at unity");
    }

    {
        // Automation relies on the IDs surviving a save/load round trip.
        MyFirstResonanceSuppressorAudioProcessor source;
        prepare (source);
        setParameterValue (source, ParamIDs::depth, 17.5f);
        setParameterValue (source, ParamIDs::sensitivity, 11.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstResonanceSuppressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto depth = restored.getValueTreeState().getRawParameterValue (ParamIDs::depth)->load();
        const auto sensitivity = restored.getValueTreeState().getRawParameterValue (ParamIDs::sensitivity)->load();

        check (approxEqual (depth, 17.5f, 0.01f), "depth survives a state round trip");
        check (approxEqual (sensitivity, 11.0f, 0.01f), "sensitivity survives a state round trip");
    }

    return report();
}
