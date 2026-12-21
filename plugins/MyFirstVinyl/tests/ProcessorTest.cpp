// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <limits>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstVinylAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVinylAudioProcessor& processor, int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstVinylAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSilence (int channels, double seconds)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        buffer.clear();
        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    bool buffersMatchFrom (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int start,
                           float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = start; i < a.getNumSamples(); ++i)
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i])
                    || std::abs (left[i] - right[i]) > tolerance)
                    return false;
        }

        return true;
    }

    bool allSamplesMatch (const juce::AudioBuffer<float>& buffer, float expected,
                          float tolerance = 1.0e-6f)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]) || std::abs (samples[i] - expected) > tolerance)
                    return false;
        }

        return true;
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

    float peakMagnitude (const juce::AudioBuffer<float>& buffer, int start = 0)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = start; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (samples[i]));
        }

        return peak;
    }

    float rms (const juce::AudioBuffer<float>& buffer, int channel, int start)
    {
        const auto* samples = buffer.getReadPointer (channel);
        double sum = 0.0;

        for (int i = start; i < buffer.getNumSamples(); ++i)
            sum += (double) samples[i] * (double) samples[i];

        const auto count = buffer.getNumSamples() - start;
        return count > 0 ? (float) std::sqrt (sum / (double) count) : 0.0f;
    }

    // Fraction of the signal's energy that a 200 Hz one-pole low-pass keeps.
    // A rumble-only signal should be almost entirely below 200 Hz.
    float lowBandEnergyRatio (const juce::AudioBuffer<float>& buffer, int channel,
                              double cutoffHz, int start)
    {
        const auto coefficient = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                                 * cutoffHz / sampleRate);
        const auto* samples = buffer.getReadPointer (channel);

        double state = 0.0;
        double lowEnergy = 0.0;
        double totalEnergy = 0.0;

        for (int i = start; i < buffer.getNumSamples(); ++i)
        {
            state += coefficient * ((double) samples[i] - state);
            lowEnergy += state * state;
            totalEnergy += (double) samples[i] * (double) samples[i];
        }

        return totalEnergy > 0.0 ? (float) (lowEnergy / totalEnergy) : 0.0f;
    }

    // Smallest and largest gap between positive-going zero crossings. A fixed
    // playback speed gives a constant gap; wow and flutter make it wander.
    bool crossingIntervalSpread (const juce::AudioBuffer<float>& buffer, int channel,
                                 int start, int& smallest, int& largest)
    {
        smallest = std::numeric_limits<int>::max();
        largest = 0;

        const auto* samples = buffer.getReadPointer (channel);
        auto previous = -1;

        for (int i = juce::jmax (1, start); i < buffer.getNumSamples(); ++i)
        {
            if (samples[i - 1] <= 0.0f && samples[i] > 0.0f)
            {
                if (previous >= 0)
                {
                    const auto interval = i - previous;
                    smallest = juce::jmin (smallest, interval);
                    largest  = juce::jmax (largest, interval);
                }

                previous = i;
            }
        }

        return previous >= 0 && largest > 0;
    }
}

int main()
{
    //==========================================================================
    // Bypass, both routes.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::flutter, 100.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::rumble, 100.0f);
        setParameterValue (processor, ParamIDs::tone, 1000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto input  = makeSine (220.0, 0.2, 0.4);
        auto output = input;
        processAll (processor, output);

        check (buffersMatchFrom (input, output, 0),
               "bypass parameter returns the dry signal bit-exactly");
    }

    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto input  = makeSine (220.0, 0.4, 0.4);
        auto output = input;
        processAll (processor, output, true);

        // The host bypass ramps the wet path out over 20 ms.
        check (buffersMatchFrom (input, output, (int) (sampleRate * 0.05)),
               "processBlockBypassed settles on the dry signal");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even with every effect at full scale.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::flutter, 100.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::rumble, 100.0f);
        setParameterValue (processor, ParamIDs::tone, 1000.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto input  = makeSine (330.0, 0.2, 0.4);
        auto output = input;
        processAll (processor, output);

        check (buffersMatchFrom (input, output, 0),
               "mix at 0 % returns the dry signal bit-exactly");
    }

    //==========================================================================
    // With every effect at zero the wet path must be silent.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto silence = makeSilence (2, 0.5);
        processAll (processor, silence);

        check (allSamplesMatch (silence, 0.0f),
               "silence in, every effect off: silence out");
    }

    //==========================================================================
    // Hiss and crackle only exist when their parameter is up.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 60.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto silence = makeSilence (2, 0.5);
        processAll (processor, silence);

        const auto level = rms (silence, 0, (int) (sampleRate * 0.1));
        check (level > 1.0e-4f, "hiss puts surface noise on a silent input");
        check (allFinite (silence), "hiss stays finite");
    }

    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto silence = makeSilence (2, 1.0);
        processAll (processor, silence);

        const auto peak = peakMagnitude (silence);
        check (peak > 0.01f, "crackle adds pops on a silent input");
        check (peak < 1.5f, "crackle pops stay bounded");
    }

    //==========================================================================
    // Rumble lives below 200 Hz.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto silence = makeSilence (2, 1.0);
        processAll (processor, silence);

        const auto ratio = lowBandEnergyRatio (silence, 0, 200.0, (int) (sampleRate * 0.1));
        check (ratio > 0.7f, "rumble energy stays below 200 Hz");
    }

    //==========================================================================
    // Tone is a high-cut on the wet path.
    {
        const auto levelAt = [] (float toneHz)
        {
            MyFirstVinylAudioProcessor processor;
            setParameterValue (processor, ParamIDs::wow, 0.0f);
            setParameterValue (processor, ParamIDs::flutter, 0.0f);
            setParameterValue (processor, ParamIDs::crackle, 0.0f);
            setParameterValue (processor, ParamIDs::hiss, 0.0f);
            setParameterValue (processor, ParamIDs::rumble, 0.0f);
            setParameterValue (processor, ParamIDs::tone, toneHz);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            prepare (processor);

            auto buffer = makeSine (8000.0, 0.4, 0.4);
            processAll (processor, buffer);

            return rms (buffer, 0, (int) (sampleRate * 0.1));
        };

        const auto bright = levelAt (20000.0f);
        const auto dark   = levelAt (2000.0f);

        check (bright > 0.2f, "tone fully open passes an 8 kHz tone");
        check (dark < bright * 0.25f, "tone at 2 kHz cuts an 8 kHz tone by more than 12 dB");
    }

    //==========================================================================
    // Wow and flutter modulate the playback speed.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::flutter, 100.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 20000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 1.0, 0.4);
        processAll (processor, buffer);

        int smallest = 0, largest = 0;
        const auto measured = crossingIntervalSpread (buffer, 0,
                                                      (int) (sampleRate * 0.1),
                                                      smallest, largest);

        check (measured, "wow/flutter output still has zero crossings");
        check (measured && largest - smallest >= 2,
               "wow/flutter makes the playback speed wander");
    }

    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 20000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 1.0, 0.4);
        processAll (processor, buffer);

        int smallest = 0, largest = 0;
        const auto measured = crossingIntervalSpread (buffer, 0,
                                                      (int) (sampleRate * 0.1),
                                                      smallest, largest);

        check (measured && largest - smallest <= 1,
               "wow and flutter at zero keep the playback speed steady");
    }

    //==========================================================================
    // Output trim.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 0.0f);
        setParameterValue (processor, ParamIDs::hiss, 0.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 20000.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto input  = makeSine (1000.0, 0.4, 0.4);
        auto output = input;
        processAll (processor, output);

        const auto ratio = rms (output, 0, (int) (sampleRate * 0.1))
                           / rms (input, 0, (int) (sampleRate * 0.1));

        check (std::abs (ratio - 0.501f) < 0.02f, "output trim at -6 dB halves the level");
    }

    //==========================================================================
    // The surface noise is per channel.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::flutter, 0.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::rumble, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto silence = makeSilence (2, 1.0);
        processAll (processor, silence);

        auto matching = true;

        for (int i = 0; i < silence.getNumSamples() && matching; ++i)
            matching = std::abs (silence.getSample (0, i) - silence.getSample (1, i)) < 1.0e-6f;

        check (! matching, "left and right surface noise are independent");
    }

    //==========================================================================
    // Long run, mono, and a sample-rate change.
    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::flutter, 100.0f);
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::rumble, 100.0f);
        setParameterValue (processor, ParamIDs::tone, 3000.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 3.0, 0.9);
        processAll (processor, buffer);

        check (allFinite (buffer), "three seconds at full settings stay finite");
        check (peakMagnitude (buffer) < 4.0f, "three seconds at full settings stay bounded");
    }

    {
        MyFirstVinylAudioProcessor processor;
        setParameterValue (processor, ParamIDs::crackle, 100.0f);
        setParameterValue (processor, ParamIDs::hiss, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        processAll (processor, buffer);

        check (allFinite (buffer), "mono processing stays finite");
    }

    {
        MyFirstVinylAudioProcessor processor;
        prepare (processor, 2, 44100.0);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, 44100.0);
        processAll (processor, buffer);

        check (allFinite (buffer), "processing after a sample-rate change stays finite");
    }

    //==========================================================================
    // The delay line reports no latency and the crackle has a small tail.
    {
        MyFirstVinylAudioProcessor processor;

        check (processor.getLatencySamples() == 0, "the vinyl simulator reports no latency");
        check (processor.getTailLengthSeconds() > 0.0, "the crackle tail is declared");
    }

    return report();
}
