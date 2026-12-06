// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstRotarySpeakerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstRotarySpeakerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstRotarySpeakerAudioProcessor& processor,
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

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length, int channel)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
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

    // Frequency from upward zero crossings, interpolated to a fraction of a
    // sample. A pitch shift from the Doppler sweep shows up as a different
    // count over the same window.
    double measuredFrequency (const juce::AudioBuffer<float>& buffer,
                              int channel, int start, int length)
    {
        std::vector<double> crossings;

        for (int i = start + 1; i < start + length; ++i)
        {
            const auto previous = buffer.getSample (channel, i - 1);
            const auto current  = buffer.getSample (channel, i);

            if (previous < 0.0f && current >= 0.0f)
            {
                const auto fraction = (double) -previous / (double) (current - previous);
                crossings.push_back ((double) (i - 1) + fraction);
            }
        }

        if (crossings.size() < 2)
            return 0.0;

        const auto span = crossings.back() - crossings.front();

        return span > 0.0 ? (double) (crossings.size() - 1) * sampleRate / span : 0.0;
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Mix is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so 0.9999 Hz must not print as "1000 mHz".
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        auto* rate = processor.getValueTreeState().getParameter (ParamIDs::rate);

        for (const auto value : { 0.1f, 1.0f, 0.9994f, 0.9995f, 0.9999f, 4.0f, 10.0f })
        {
            const auto first = rate->getText (rate->convertTo0to1 (value), 32);
            const auto back = rate->convertFrom0to1 (rate->getValueForText (first));
            const auto second = rate->getText (rate->convertTo0to1 (back), 32);
            const auto message = "rate text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }

        check (rate->getText (rate->convertTo0to1 (0.1f), 32).contains ("mHz"),
               "a sub-hertz rate is shown in millihertz");

        auto* crossover = processor.getValueTreeState().getParameter (ParamIDs::crossover);

        for (const auto value : { 200.0f, 800.0f, 1999.6f, 2000.0f })
        {
            const auto first = crossover->getText (crossover->convertTo0to1 (value), 32);
            const auto back = crossover->convertFrom0to1 (crossover->getValueForText (first));
            const auto second = crossover->getText (crossover->convertTo0to1 (back), 32);
            const auto message = "crossover text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }
    }

    //--------------------------------------------------------------------------
    // With both modulation depths at zero the rotor is a fixed delay, so the
    // complementary crossover must leave the level alone on either side of the
    // split frequency.
    {
        for (const auto frequency : { 100.0, 3000.0, 12000.0 })
        {
            MyFirstRotarySpeakerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::depth, 0.0f);
            setParameterValue (processor, ParamIDs::doppler, 0.0f);
            prepare (processor);

            auto buffer = makeSine (frequency, 0.300);
            const auto referenceRms = rms (buffer, 2000, 10000, 0);

            processAll (processor, buffer);

            const auto processedRms = rms (buffer, 2000, 10000, 0);
            const auto differenceDb = juce::Decibels::gainToDecibels ((float) (processedRms / referenceRms));
            const auto message = "static rotor holds the level within 0.1 dB at "
                                 + juce::String (frequency) + " Hz";

            check (std::abs (differenceDb) < 0.1f, message.toRawUTF8());
        }
    }

    //--------------------------------------------------------------------------
    // Depth is the amplitude modulation: the rotor faces and then turns away
    // from the microphone, so a steady tone must be chopped.
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::doppler, 0.0f);
        setParameterValue (processor, ParamIDs::rate, 4.0f);
        prepare (processor);

        // A tone well above the split keeps the measurement on the horn,
        // whose amplitude is the one the Depth knob controls directly.
        auto buffer = makeSine (4000.0, 1.000);
        processAll (processor, buffer);

        const auto window = (int) (sampleRate * 0.010);
        auto loudest = 0.0;
        auto quietest = 1.0e9;

        for (int start = (int) (sampleRate * 0.100);
             start + window < buffer.getNumSamples();
             start += window)
        {
            const auto level = rms (buffer, start, window, 0);
            loudest = juce::jmax (loudest, level);
            quietest = juce::jmin (quietest, level);
        }

        check (loudest > 4.0 * quietest, "full depth chops a steady tone by more than 12 dB");
        check (isFinite (buffer), "a fully modulated rotor stays finite");
    }

    //--------------------------------------------------------------------------
    // The two virtual microphones sit on opposite sides, so identical input on
    // both channels must come out different once the width is opened.
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::doppler, 0.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.500);
        processAll (processor, buffer);

        float maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference > 1.0e-3f,
               "two microphones make the channels differ from identical input");
    }

    //--------------------------------------------------------------------------
    // A closed width has to collapse the output to mono: the second microphone
    // then sits where the first one is.
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::doppler, 100.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.500);
        processAll (processor, buffer);

        float maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference < 1.0e-5f, "width at 0 % keeps the two channels identical");
    }

    //--------------------------------------------------------------------------
    // Doppler: at 6 Hz the delay sweeps fastest a quarter of a cycle in, which
    // is 3 ms of the 200 ms buffer. The rotor is approaching the microphone
    // there, so the delay is growing and the tone must drop in pitch.
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::doppler, 100.0f);
        setParameterValue (processor, ParamIDs::rate, 6.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        processAll (processor, buffer);

        const auto windowStart = (int) (sampleRate * 0.040);
        const auto windowLength = (int) (sampleRate * 0.010);
        const auto frequency = measuredFrequency (buffer, 0, windowStart, windowLength);

        check (frequency > 900.0 && frequency < 980.0,
               ("the Doppler sweep drops a 1 kHz tone to " + juce::String (frequency, 1) + " Hz")
                   .toRawUTF8());

        // The same buffer with the sweep disabled has to stay at 1 kHz, which
        // proves the measurement itself is not drifting.
        MyFirstRotarySpeakerAudioProcessor flat;
        setParameterValue (flat, ParamIDs::depth, 0.0f);
        setParameterValue (flat, ParamIDs::doppler, 0.0f);
        setParameterValue (flat, ParamIDs::rate, 6.0f);
        prepare (flat);

        auto reference = makeSine (1000.0, 0.200);
        processAll (flat, reference);

        const auto referenceFrequency = measuredFrequency (reference, 0, windowStart, windowLength);

        check (std::abs (referenceFrequency - 1000.0) < 1.0,
               "with no Doppler the same window measures 1 kHz");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        prepare (processor);

        // The wet mix is still at its default: let the fade to dry complete.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // A loud square wave at the top of every range is the worst case for
        // the interpolating taps and the crossover.
        MyFirstRotarySpeakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::doppler, 100.0f);
        setParameterValue (processor, ParamIDs::rate, 10.0f);
        setParameterValue (processor, ParamIDs::crossover, 200.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> square (2, blockSize * 40);

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 12) % 2 == 0 ? 0.9f : -0.9f;
        }

        processAll (processor, square);

        check (isFinite (square), "an extreme square wave keeps every sample finite");
        check (peakMagnitude (square) < 4.0f, "an extreme square wave does not run away");
    }

    //--------------------------------------------------------------------------
    {
        // Mono is a supported layout: the drum and horn still rotate, and the
        // output must carry signal rather than fall silent.
        MyFirstRotarySpeakerAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> mono (1, blockSize * 8);
        fillWithSine (mono, 440.0, sampleRate);

        processAll (processor, mono);

        check (isFinite (mono) && peakMagnitude (mono) > 0.1f,
               "a mono session still produces a rotating signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstRotarySpeakerAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 2.5f);
        setParameterValue (processor, ParamIDs::depth, 75.0f);
        setParameterValue (processor, ParamIDs::doppler, 25.0f);
        setParameterValue (processor, ParamIDs::crossover, 1200.0f);
        setParameterValue (processor, ParamIDs::width, 40.0f);
        setParameterValue (processor, ParamIDs::mix, 35.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstRotarySpeakerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto read = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (read (ParamIDs::rate) - 2.5f) < 0.05f
                   && std::abs (read (ParamIDs::depth) - 75.0f) < 0.05f
                   && std::abs (read (ParamIDs::doppler) - 25.0f) < 0.05f
                   && std::abs (read (ParamIDs::crossover) - 1200.0f) < 1.0f
                   && std::abs (read (ParamIDs::width) - 40.0f) < 0.05f
                   && std::abs (read (ParamIDs::mix) - 35.0f) < 0.05f
                   && std::abs (read (ParamIDs::output) + 3.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
