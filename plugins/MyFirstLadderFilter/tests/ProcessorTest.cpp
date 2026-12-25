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

    // Runs some audio through so the 20 ms smoothers reach their targets before
    // the buffer that is actually measured.
    void warmUp (MyFirstLadderFilterAudioProcessor& processor)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();
        processAll (processor, buffer);
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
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
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    // Goertzel magnitude at one bin: enough to measure a single harmonic
    // without pulling in an FFT dependency.
    double goertzelMagnitude (const float* samples, int count, double frequency, double rate)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / rate;
        const auto coeff = 2.0 * std::cos (omega);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < count; ++i)
        {
            const auto s0 = (double) samples[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return std::sqrt (juce::jmax (0.0, power));
    }

    double measureGainDb (float cutoff, float resonance, float drive, float output,
                          int slopeIndex, double frequency)
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, cutoff);
        setParameterValue (processor, ParamIDs::resonance, resonance);
        setParameterValue (processor, ParamIDs::drive, drive);
        setParameterValue (processor, ParamIDs::output, output);
        setParameterValue (processor, ParamIDs::slope, (float) slopeIndex);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }

    double thirdHarmonicRatioDb (float driveDb)
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 20000.0f);
        setParameterValue (processor, ParamIDs::resonance, 0.0f);
        setParameterValue (processor, ParamIDs::drive, driveDb);
        setParameterValue (processor, ParamIDs::slope, 0.0f);   // 12 dB/oct keeps phase flat

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.3f);
        processAll (processor, buffer);

        const auto* samples = buffer.getReadPointer (0);
        const auto start = buffer.getNumSamples() / 2;
        const auto count = buffer.getNumSamples() - start;

        const auto fundamental = goertzelMagnitude (samples + start, count, 1000.0, sampleRate);
        const auto third = goertzelMagnitude (samples + start, count, 3000.0, sampleRate);

        return juce::Decibels::gainToDecibels (third / juce::jmax (1.0e-9, fundamental), -120.0);
    }
}

int main()
{
    //==========================================================================
    // Below the cutoff the filter passes the signal at unity.
    {
        const auto gain = measureGainDb (20000.0f, 0.0f, 0.0f, 0.0f, 1, 1000.0);

        check (gain > -0.5 && gain < 0.5, "a tone below the cutoff passes at unity");
    }

    //==========================================================================
    // Above the cutoff it attenuates, and 24 dB/oct is steeper than 12 dB/oct.
    {
        const auto twoPole   = measureGainDb (500.0f, 0.0f, 0.0f, 0.0f, 0, 5000.0);
        const auto fourPole  = measureGainDb (500.0f, 0.0f, 0.0f, 0.0f, 1, 5000.0);

        check (twoPole < -15.0, "12 dB/oct rolls off above the cutoff");
        check (fourPole < -30.0, "24 dB/oct rolls off hard above the cutoff");
        check (fourPole < twoPole - 10.0, "24 dB/oct is steeper than 12 dB/oct");
    }

    //==========================================================================
    // Resonance lifts the level at the cutoff frequency.
    {
        const auto flat = measureGainDb (1000.0f, 0.0f, 0.0f, 0.0f, 1, 1000.0);
        const auto peak = measureGainDb (1000.0f, 80.0f, 0.0f, 0.0f, 1, 1000.0);

        check (flat < -6.0, "without resonance the 24 dB corner is well down at cutoff");
        check (peak > flat + 3.0, "resonance lifts the level at the cutoff");
    }

    //==========================================================================
    // Drive adds harmonics.
    {
        const auto clean = thirdHarmonicRatioDb (0.0f);
        const auto hot   = thirdHarmonicRatioDb (24.0f);

        check (clean < -20.0, "a clean drive keeps the 3rd harmonic low");
        check (hot > clean + 12.0, "drive adds 3rd-harmonic content");
    }

    //==========================================================================
    // The output trim is independent of the filter.
    {
        const auto gain = measureGainDb (20000.0f, 0.0f, 0.0f, 6.0f, 1, 1000.0);

        check (gain > 5.7 && gain < 6.3, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Mix 0 % is a bit-exact pass-through.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 500.0f);
        setParameterValue (processor, ParamIDs::resonance, 60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "mix 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 500.0f);
        setParameterValue (processor, ParamIDs::resonance, 60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);
        warmUp (processor);   // let the bypass crossfade settle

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
    // Silence in stays silent out, even with the filter wide open.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 1000.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Full resonance and full drive stay bounded and finite.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 800.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 24.0f);

        prepare (processor);

        auto buffer = makeSine (200.0, 1.0, 1.0f);
        processAll (processor, buffer);

        bool finite = true;
        bool bounded = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (! std::isfinite (samples[i]))
                    finite = false;

                if (std::abs (samples[i]) > 100.0f)
                    bounded = false;
            }
        }

        check (finite, "max resonance and drive stay finite");
        check (bounded, "max resonance and drive stay bounded");
    }

    //==========================================================================
    // The cutoff tracks the session sample rate.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 1000.0f);
        setParameterValue (processor, ParamIDs::slope, 1.0f);

        prepare (processor, 96000.0);

        auto buffer = makeSine (5000.0, 0.5, 0.1f, 96000.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain < -30.0, "the filter rolls off the same at 96 kHz");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 500.0f);
        setParameterValue (processor, ParamIDs::slope, 1.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 5000.0, sampleRate);
        buffer.applyGain (0.1f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain < -30.0, "mono input is filtered");
    }

    //==========================================================================
    // State round-trips through the session blob.
    {
        MyFirstLadderFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 2500.0f);
        setParameterValue (processor, ParamIDs::resonance, 45.0f);
        setParameterValue (processor, ParamIDs::drive, 7.5f);
        setParameterValue (processor, ParamIDs::slope, 0.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);
        setParameterValue (processor, ParamIDs::mix, 65.0f);

        juce::MemoryBlock blob;
        processor.getStateInformation (blob);

        MyFirstLadderFilterAudioProcessor restored;
        restored.setStateInformation (blob.getData(), (int) blob.getSize());

        auto realValue = [] (juce::AudioProcessorValueTreeState& state, const char* id)
        {
            auto* parameter = state.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        const auto cutoff = realValue (restored.getValueTreeState(), ParamIDs::cutoff);
        const auto slope  = realValue (restored.getValueTreeState(), ParamIDs::slope);
        const auto mix    = realValue (restored.getValueTreeState(), ParamIDs::mix);

        check (approxEqual (cutoff, 2500.0f, 1.0f), "cutoff survives a state round-trip");
        check (approxEqual (slope, 0.0f, 1.0e-4f), "slope survives a state round-trip");
        check (approxEqual (mix, 65.0f, 0.1f), "mix survives a state round-trip");
    }

    //==========================================================================
    // Every parameter formats itself, as the CLAP validator requires.
    {
        MyFirstLadderFilterAudioProcessor processor;
        auto& state = processor.getValueTreeState();

        bool allFormatted = true;

        for (const auto* id : { ParamIDs::cutoff, ParamIDs::resonance, ParamIDs::drive,
                                ParamIDs::slope, ParamIDs::output, ParamIDs::mix })
        {
            if (auto* parameter = state.getParameter (id))
            {
                const auto text = parameter->getText (parameter->getValue(), 32);

                if (text.isEmpty() || text != parameter->getText (parameter->getValue(), 32))
                    allFormatted = false;
            }
            else
            {
                allFormatted = false;
            }
        }

        check (allFormatted, "every parameter has a stable display string");
    }

    return report();
}
