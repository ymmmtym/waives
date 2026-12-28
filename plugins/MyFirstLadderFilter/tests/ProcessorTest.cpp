// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstLadderFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLadderFilterAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstLadderFilterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    // Steady-state gain applied to a sine, measured over the second half so the
    // filter's start-up transient does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    double measureGainDb (float cutoff, float resonance, float driveDb, double frequency,
                          float amplitude = 0.1f)
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, cutoff);
        setParameterValue (processor, ParamIDs::resonance, resonance);
        setParameterValue (processor, ParamIDs::drive, driveDb);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, amplitude);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % and both bypass routes leave the signal untouched.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 400.0f);
        setParameterValue (processor, ParamIDs::resonance, 90.0f);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "Mix 0 % is a bit-exact pass-through");
    }

    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 400.0f);
        setParameterValue (processor, ParamIDs::resonance, 90.0f);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.2f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() passes the signal through");
    }

    //==========================================================================
    // The lowpass keeps the passband and removes the stopband.
    {
        const auto low  = measureGainDb (1000.0f, 0.0f, 0.0f, 100.0);
        const auto high = measureGainDb (1000.0f, 0.0f, 0.0f, 8000.0);

        check (low > -0.5f && low < 0.5f, "100 Hz passes a 1 kHz cutoff without a level change");
        check (high < -20.0f, "8 kHz is at least 20 dB down a 1 kHz cutoff");
        check (low - high > 20.0f, "the four poles actually filter");
    }

    //==========================================================================
    // Resonance lifts the corner without changing the passband.
    {
        const auto flat = measureGainDb (1000.0f, 0.0f, 0.0f, 1000.0, 0.05f);
        const auto resonant = measureGainDb (1000.0f, 70.0f, 0.0f, 1000.0, 0.05f);

        check (resonant - flat > 6.0f, "70 % resonance lifts the cutoff by more than 6 dB");

        const auto lowFlat = measureGainDb (1000.0f, 0.0f, 0.0f, 100.0, 0.05f);
        const auto lowResonant = measureGainDb (1000.0f, 80.0f, 0.0f, 100.0, 0.05f);

        check (std::abs (lowResonant - lowFlat) < 1.0f,
               "resonance does not change the low-frequency level");
    }

    //==========================================================================
    // Drive saturates the input and adds level.
    {
        const auto clean = measureGainDb (20000.0f, 0.0f, 0.0f, 100.0, 0.05f);
        const auto driven = measureGainDb (20000.0f, 0.0f, 18.0f, 100.0, 0.05f);

        check (driven - clean > 6.0f, "18 dB drive raises the level of a quiet sine");
    }

    //==========================================================================
    // The output trim is independent of the filter.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 20000.0f);
        setParameterValue (processor, ParamIDs::resonance, 0.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 5.7 && gain < 6.3, "output +6 dB adds about 6 dB");
    }

    //==========================================================================
    // Silence stays silent.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 800.0f);
        setParameterValue (processor, ParamIDs::resonance, 60.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 2048);
        buffer.clear();

        juce::AudioBuffer<float> silence (2, 2048);
        silence.clear();

        processAll (processor, buffer);

        check (buffersMatch (buffer, silence), "silence in produces silence out");
    }

    //==========================================================================
    // Mono is supported, and the two channels do not leak into each other.
    {
        MyFirstLadderFilterAudioProcessor monoProcessor;
        setParameterValue (monoProcessor, ParamIDs::cutoff, 500.0f);
        setParameterValue (monoProcessor, ParamIDs::mix, 100.0f);

        prepare (monoProcessor, sampleRate, 1);

        auto mono = makeSine (4000.0, 0.5, 0.2f, sampleRate, 1);
        const auto monoReference = mono;

        processAll (monoProcessor, mono);

        check (gainDb (monoReference, mono, 0) < -20.0,
               "a mono buffer is filtered, not skipped");

        MyFirstLadderFilterAudioProcessor stereoProcessor;
        setParameterValue (stereoProcessor, ParamIDs::cutoff, 1000.0f);
        setParameterValue (stereoProcessor, ParamIDs::mix, 100.0f);

        prepare (stereoProcessor);

        juce::AudioBuffer<float> stereo (2, 4096);
        stereo.clear();

        for (int i = 0; i < stereo.getNumSamples(); ++i)
            stereo.setSample (0, i, 0.2f * std::sin (0.05f * (float) i));

        processAll (stereoProcessor, stereo);

        auto rightPeak = 0.0f;

        for (int i = 0; i < stereo.getNumSamples(); ++i)
            rightPeak = juce::jmax (rightPeak, std::abs (stereo.getSample (1, i)));

        check (rightPeak < 1.0e-9f, "a silent right channel stays silent beside a driven left");
    }

    //==========================================================================
    // Maximum resonance and drive stay bounded instead of running away.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 500.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto buffer = makeSine (100.0, 1.0, 0.9f);
        processAll (processor, buffer);

        auto peak = 0.0f;
        auto finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                finite = finite && std::isfinite (samples[i]);
                peak = juce::jmax (peak, std::abs (samples[i]));
            }
        }

        check (finite, "full resonance and drive never produce a NaN or infinity");
        check (peak < 100.0f, "full resonance and drive stay bounded");
    }

    //==========================================================================
    // State round-trips through the session blob.
    {
        MyFirstLadderFilterAudioProcessor source;
        setParameterValue (source, ParamIDs::cutoff, 4000.0f);
        setParameterValue (source, ParamIDs::resonance, 60.0f);
        setParameterValue (source, ParamIDs::drive, 9.0f);
        setParameterValue (source, ParamIDs::mix, 40.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);
        setParameterValue (source, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstLadderFilterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto valueOf = [] (MyFirstLadderFilterAudioProcessor& processor,
                                 const char* id)
        {
            return processor.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (valueOf (restored, ParamIDs::cutoff) - 4000.0f) < 0.1f,
               "cutoff survives state save and restore");
        check (std::abs (valueOf (restored, ParamIDs::resonance) - 60.0f) < 0.1f,
               "resonance survives state save and restore");
        check (std::abs (valueOf (restored, ParamIDs::drive) - 9.0f) < 0.1f,
               "drive survives state save and restore");
        check (std::abs (valueOf (restored, ParamIDs::mix) - 40.0f) < 0.1f,
               "mix survives state save and restore");
        check (std::abs (valueOf (restored, ParamIDs::output) + 3.0f) < 0.1f,
               "output survives state save and restore");
        check (valueOf (restored, ParamIDs::bypass) > 0.5f,
               "bypass survives state save and restore");
    }

    return report();
}
