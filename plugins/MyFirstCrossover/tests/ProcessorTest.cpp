// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <functional>
#include <iterator>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Long enough for the 20 ms gain ramps and the filter startup transient to
    // be over before anything is measured.
    constexpr double measureStart = 0.7;
    constexpr double measureLength = 0.3;

    void setParameterValue (MyFirstCrossoverAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCrossoverAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCrossoverAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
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

    double gainDb (const juce::AudioBuffer<float>& output,
                   const juce::AudioBuffer<float>& input,
                   int channel)
    {
        const auto start  = (int) (measureStart * sampleRate);
        const auto length = (int) (measureLength * sampleRate);

        const auto reference = rms (input, channel, start, length);
        const auto measured  = rms (output, channel, start, length);

        return juce::Decibels::gainToDecibels (measured / reference, -200.0);
    }

    // Skips the 20 ms crossfade, which is allowed to differ from the input.
    float maxDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        float peak = 0.0f;
        const auto start = (int) (0.25 * sampleRate);

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = start; i < a.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (a.getSample (channel, i)
                                                   - b.getSample (channel, i)));

        return peak;
    }

    // Runs one sine through a freshly configured processor and returns the
    // steady-state gain of the output against the input, in dB.
    double measureGain (double frequency,
                        const std::function<void (MyFirstCrossoverAudioProcessor&)>& configure,
                        int channels = 2)
    {
        MyFirstCrossoverAudioProcessor processor;
        prepare (processor, channels);
        configure (processor);

        auto input = makeSine (frequency, measureStart + measureLength, channels);
        auto output = input;

        processAll (processor, output);

        return gainDb (output, input, 0);
    }
}

int main()
{
    // The three bands of an LR4 splitter recombine to an all-pass, so with all
    // gains at 0 dB the output level must match the input at every frequency,
    // including exactly at both crossovers.
    {
        constexpr double frequencies[] = { 40.0, 250.0, 3000.0, 12000.0 };
        constexpr const char* descriptions[] = { "flat sum at 40 Hz",
                                                 "flat sum at the low/mid crossover",
                                                 "flat sum at the mid/high crossover",
                                                 "flat sum at 12 kHz" };

        for (size_t index = 0; index < std::size (frequencies); ++index)
        {
            const auto gain = measureGain (frequencies[index],
                                           [] (MyFirstCrossoverAudioProcessor&) {});

            check (std::abs (gain) < 0.3, descriptions[index]);
        }
    }

    // Per-band gain only touches its own band.
    {
        const auto gain = measureGain (100.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::solo, 1.0f);
            setParameterValue (processor, ParamIDs::lowGain, -12.0f);
        });

        check (std::abs (gain + 12.0) < 0.5, "low gain -12 dB lowers the soloed low band by 12 dB");
    }

    {
        const auto gain = measureGain (100.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::midGain, -12.0f);
            setParameterValue (processor, ParamIDs::highGain, -12.0f);
        });

        check (std::abs (gain) < 0.3, "mid and high gain leave a 100 Hz sine alone");
    }

    {
        const auto gain = measureGain (8000.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::highGain, 6.0f);
        });

        check (std::abs (gain - 6.0) < 0.5, "high gain +6 dB lifts an 8 kHz sine by 6 dB");
    }

    // Solo must isolate one band, so a tone well outside it disappears.
    {
        const auto gain = measureGain (5000.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::solo, 1.0f);
        });

        check (gain < -40.0, "low solo removes a 5 kHz sine");
    }

    {
        const auto gain = measureGain (100.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::solo, 3.0f);
        });

        check (gain < -40.0, "high solo removes a 100 Hz sine");
    }

    {
        const auto gain = measureGain (1000.0, [] (MyFirstCrossoverAudioProcessor& processor)
        {
            setParameterValue (processor, ParamIDs::solo, 2.0f);
        });

        check (std::abs (gain) < 0.5, "mid solo keeps a 1 kHz sine at unity");
    }

    // Bypass, both through the parameter and through the host, is a plain copy.
    {
        MyFirstCrossoverAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto input = makeSine (250.0, 1.0);
        auto output = input;
        processAll (processor, output);

        check (maxDifference (output, input) < 1.0e-6f, "bypass parameter passes audio through unchanged");
    }

    {
        MyFirstCrossoverAudioProcessor processor;
        prepare (processor);

        auto input = makeSine (250.0, 1.0);
        auto output = input;
        processAll (processor, output, true);

        check (maxDifference (output, input) < 1.0e-6f, "host bypass passes audio through unchanged");
    }

    // A mono layout is supported and still sums flat.
    {
        MyFirstCrossoverAudioProcessor processor;
        prepare (processor, 1);

        auto input = makeSine (250.0, measureStart + measureLength, 1);
        auto output = input;
        processAll (processor, output);

        check (std::abs (gainDb (output, input, 0)) < 0.3, "mono layout sums flat");
    }

    // Session state round-trips.
    {
        MyFirstCrossoverAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::lowMid, 400.0f);
        setParameterValue (processor, ParamIDs::solo, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCrossoverAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto* lowMid = restored.getValueTreeState().getRawParameterValue (ParamIDs::lowMid);
        const auto* solo   = restored.getValueTreeState().getRawParameterValue (ParamIDs::solo);

        check (std::abs (lowMid->load() - 400.0f) < 1.0f && (int) solo->load() == 2,
               "state round-trips the crossover and the solo band");
    }

    // The frequency display is what the host shows and what a saved preset
    // stores, so it has to convert back: "1.00 kHz" must not read as 1 Hz.
    {
        MyFirstCrossoverAudioProcessor processor;

        for (const auto* id : { ParamIDs::lowMid, ParamIDs::midHigh })
        {
            const auto* parameter = processor.getValueTreeState().getParameter (id);
            auto worst = 0.0f;

            for (int value = (int) std::ceil (parameter->getNormalisableRange().start);
                 value <= (int) parameter->getNormalisableRange().end;
                 value += 7)
            {
                const auto text    = parameter->getText (parameter->convertTo0to1 ((float) value), 0);
                const auto parsed  = parameter->convertFrom0to1 (parameter->getValueForText (text));
                worst = juce::jmax (worst, std::abs (parsed - (float) value));
            }

            check (worst <= 10.0f, "the frequency text converts back to the same value");
        }
    }

    return failureCount() == 0 ? 0 : 1;
}
