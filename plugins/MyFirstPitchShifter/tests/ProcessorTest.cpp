// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstPitchShifterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPitchShifterAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstPitchShifterAudioProcessor& processor,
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

    // Hann-windowed single-bin DFT magnitude. Enough to prove where the energy
    // moved without pulling in a whole FFT.
    double toneMagnitude (const juce::AudioBuffer<float>& buffer, int channel,
                          double frequency, int start, int length)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0;
        double imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto window = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                      * (double) i / (double) (length - 1));
            const auto value = window * (double) buffer.getSample (channel, start + i);

            real += value * std::cos (omega * i);
            imaginary += value * std::sin (omega * i);
        }

        return std::sqrt (real * real + imaginary * imaginary) / (double) length;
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
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Unison must be an exact pass-through: the two static taps would
        // otherwise comb the signal.
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "0 semitones at 100 % mix passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, 12.0f);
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
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::pitch, 7.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPitchShifterAudioProcessor processor;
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
        MyFirstPitchShifterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::pitch, 12.0f);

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
        // +12 semitones doubles the frequency: 220 Hz in, 440 Hz out.
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.000);
        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.400);
        const auto length = (int) (sampleRate * 0.400);

        const auto shifted = toneMagnitude (buffer, 0, 440.0, start, length);
        const auto original = toneMagnitude (buffer, 0, 220.0, start, length);

        check (shifted > 5.0 * original,
               "+12 semitones moves the energy from 220 Hz to 440 Hz");
        check (isFinite (buffer), "a full octave up stays finite");
        check (peakMagnitude (buffer) < 1.5f, "a full octave up does not run away");
    }

    //--------------------------------------------------------------------------
    {
        // -12 semitones halves the frequency: 220 Hz in, 110 Hz out.
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, -12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.000);
        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.400);
        const auto length = (int) (sampleRate * 0.400);

        const auto shifted = toneMagnitude (buffer, 0, 110.0, start, length);
        const auto original = toneMagnitude (buffer, 0, 220.0, start, length);

        check (shifted > 5.0 * original,
               "-12 semitones moves the energy from 220 Hz to 110 Hz");
        check (isFinite (buffer), "a full octave down stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // Both channels share one window phase, so a centred source stays
        // centred instead of smearing across the image.
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, 5.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.500);
        processAll (processor, buffer);

        float maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference < 1.0e-6f,
               "identical input on both channels stays identical");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, 12.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPitchShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::pitch, -12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        // A loud square wave is the worst case for the interpolating taps.
        juce::AudioBuffer<float> square (2, blockSize * 20);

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
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so the signed semitone text has to settle in one pass.
    {
        MyFirstPitchShifterAudioProcessor processor;
        auto* pitch = processor.getValueTreeState().getParameter (ParamIDs::pitch);

        for (const auto value : { -12.0f, -7.5f, -0.01f, 0.0f, 0.01f, 7.5f, 12.0f })
        {
            const auto first = pitch->getText (pitch->convertTo0to1 (value), 32);
            const auto back = pitch->convertFrom0to1 (pitch->getValueForText (first));
            const auto second = pitch->getText (pitch->convertTo0to1 (back), 32);
            const auto message = "pitch text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }

        check (pitch->getText (pitch->convertTo0to1 (7.0f), 32).startsWith ("+"),
               "a positive transposition is shown with a sign");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPitchShifterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::pitch, -3.5f);
        setParameterValue (processor, ParamIDs::mix, 40.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstPitchShifterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* pitch = restored.getValueTreeState().getParameter (ParamIDs::pitch);
        auto* mix = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (pitch->convertFrom0to1 (pitch->getValue()) + 3.5f) < 0.05f
                   && std::abs (mix->convertFrom0to1 (mix->getValue()) - 40.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
