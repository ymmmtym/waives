// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double defaultSampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultibandSaturatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setDrives (MyFirstMultibandSaturatorAudioProcessor& processor,
                    float low, float mid, float high)
    {
        setParameterValue (processor, ParamIDs::lowDrive, low);
        setParameterValue (processor, ParamIDs::midDrive, mid);
        setParameterValue (processor, ParamIDs::highDrive, high);
    }

    void prepare (MyFirstMultibandSaturatorAudioProcessor& processor,
                  int channels = 2,
                  double sampleRate = defaultSampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandSaturatorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, float amplitude, double seconds,
                                       double sampleRate = defaultSampleRate, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) std::lround (sampleRate * seconds));

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);
            const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * (float) std::sin (increment * (double) i);
        }

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    // Correlation against a sine and cosine over a whole number of cycles, so
    // the window has no leakage.
    double magnitudeAt (const juce::AudioBuffer<float>& buffer, int channel,
                        int start, int length, double frequency, double sampleRate)
    {
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0;
        double imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto sample = (double) buffer.getSample (channel, start + i);
            real      += sample * std::cos (increment * (double) i);
            imaginary += sample * std::sin (increment * (double) i);
        }

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    // Total harmonic distortion of a steady tone, measured on the tail of the
    // buffer over an integer number of cycles.
    double totalHarmonicDistortion (const juce::AudioBuffer<float>& buffer, double frequency,
                                    double sampleRate = defaultSampleRate)
    {
        const auto cycles = 40.0;
        const auto length = (int) std::lround (cycles * sampleRate / frequency);
        const auto start = buffer.getNumSamples() - length;

        const auto fundamental = magnitudeAt (buffer, 0, start, length, frequency, sampleRate);

        if (fundamental <= 1.0e-9)
            return 0.0;

        double harmonics = 0.0;

        for (int harmonic = 2; harmonic <= 9; ++harmonic)
        {
            const auto frequencyOfHarmonic = frequency * (double) harmonic;

            if (frequencyOfHarmonic >= sampleRate * 0.45)
                break;

            const auto magnitude = magnitudeAt (buffer, 0, start, length,
                                                frequencyOfHarmonic, sampleRate);
            harmonics += magnitude * magnitude;
        }

        return std::sqrt (harmonics) / fundamental;
    }

    float maximumAbsoluteSample (const juce::AudioBuffer<float>& buffer)
    {
        auto maximum = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (! std::isfinite (samples[i]))
                    return std::numeric_limits<float>::infinity();

                maximum = juce::jmax (maximum, std::abs (samples[i]));
            }
        }

        return maximum;
    }
}

int main()
{
    // -------------------------------------------------------------------------
    // With every band's drive at 0 dB the shaper is skipped and the three bands
    // sum back to the dry signal, so the plugin must be transparent.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 0.0f, 0.0f, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "0 dB drive on every band passes the dry signal");
    }

    // -------------------------------------------------------------------------
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 18.0f, 18.0f, 18.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-9f),
               "the bypass parameter returns the dry signal at its original level");
    }

    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 18.0f, 18.0f, 18.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto warmup = makeSine (1000.0, 0.5f, 0.5);
        processAll (processor, warmup);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        juce::AudioBuffer<float> tail (2, length);
        juce::AudioBuffer<float> referenceTail (2, length);

        for (int channel = 0; channel < 2; ++channel)
        {
            tail.copyFrom (channel, 0, buffer, channel, start, length);
            referenceTail.copyFrom (channel, 0, reference, channel, start, length);
        }

        check (buffersMatch (tail, referenceTail, 1.0e-6f),
               "the host bypass returns the dry signal once the crossfade is done");
    }

    // -------------------------------------------------------------------------
    // Mix at 0 % is a dry path even with the shapers at full drive.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 24.0f, 24.0f, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the dry signal");
    }

    // -------------------------------------------------------------------------
    // Each drive only touches its own band: a 60 Hz tone sits in the low band
    // and a 5 kHz tone in the high band, well away from both crossovers.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 0.0f, 0.0f, 18.0f);
        setParameterValue (processor, ParamIDs::lowCrossover, 200.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 2500.0f);
        prepare (processor);

        auto lowTone = makeSine (60.0, 0.5f, 1.0);
        processAll (processor, lowTone);
        const auto lowToneDistortion = totalHarmonicDistortion (lowTone, 60.0);

        auto highTone = makeSine (5000.0, 0.5f, 1.0);
        processAll (processor, highTone);
        const auto highToneDistortion = totalHarmonicDistortion (highTone, 5000.0);

        check (highToneDistortion > 0.10,
               "high band drive distorts a 5 kHz tone");
        check (lowToneDistortion < 0.01,
               "high band drive leaves a 60 Hz tone clean");
    }

    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 18.0f, 0.0f, 0.0f);
        setParameterValue (processor, ParamIDs::lowCrossover, 200.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 2500.0f);
        prepare (processor);

        auto lowTone = makeSine (60.0, 0.5f, 1.0);
        processAll (processor, lowTone);
        const auto lowToneDistortion = totalHarmonicDistortion (lowTone, 60.0);

        auto highTone = makeSine (5000.0, 0.5f, 1.0);
        processAll (processor, highTone);
        const auto highToneDistortion = totalHarmonicDistortion (highTone, 5000.0);

        check (lowToneDistortion > 0.10,
               "low band drive distorts a 60 Hz tone");
        check (highToneDistortion < 0.01,
               "low band drive leaves a 5 kHz tone clean");
    }

    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 0.0f, 18.0f, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 1.0);
        processAll (processor, buffer);

        check (totalHarmonicDistortion (buffer, 1000.0) > 0.10,
               "mid band drive distorts a 1 kHz tone");
    }

    // -------------------------------------------------------------------------
    // tanh bounds each band, so even maximum drive cannot run away or produce a
    // NaN. The three bands can sum above 0 dBFS, so the bound is not 1.0.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 24.0f, 24.0f, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0f, 0.5);
        processAll (processor, buffer);

        const auto peak = maximumAbsoluteSample (buffer);
        check (std::isfinite (peak) && peak <= 3.0f,
               "maximum drive keeps the output finite and bounded");
    }

    // -------------------------------------------------------------------------
    // The output trim acts on the whole mixed signal.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 0.0f, 0.0f, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        const auto before = rms (buffer, 0, 0, buffer.getNumSamples());
        processAll (processor, buffer);
        const auto after = rms (buffer, 0, 0, buffer.getNumSamples());

        const auto ratio = after / before;
        check (std::abs (ratio - 0.501187f) < 0.005f,
               "a -6 dB output trim halves the level");
    }

    // -------------------------------------------------------------------------
    // The same drive must produce the same distortion at any session rate.
    {
        MyFirstMultibandSaturatorAudioProcessor atFortyFourOne;
        setDrives (atFortyFourOne, 0.0f, 12.0f, 0.0f);
        prepare (atFortyFourOne, 2, 44100.0);

        auto fortyFourOneBuffer = makeSine (1000.0, 0.5f, 1.0, 44100.0);
        processAll (atFortyFourOne, fortyFourOneBuffer);
        const auto atFortyFourOneDistortion = totalHarmonicDistortion (fortyFourOneBuffer, 1000.0, 44100.0);

        MyFirstMultibandSaturatorAudioProcessor atNinetySix;
        setDrives (atNinetySix, 0.0f, 12.0f, 0.0f);
        prepare (atNinetySix, 2, 96000.0);

        auto ninetySixBuffer = makeSine (1000.0, 0.5f, 1.0, 96000.0);
        processAll (atNinetySix, ninetySixBuffer);
        const auto atNinetySixDistortion = totalHarmonicDistortion (ninetySixBuffer, 1000.0, 96000.0);

        check (atFortyFourOneDistortion > 0.05 && atNinetySixDistortion > 0.05,
               "the shaper works at both 44.1 kHz and 96 kHz");
        check (std::abs (atFortyFourOneDistortion - atNinetySixDistortion) < 0.02,
               "the distortion does not change with the session sample rate");
    }

    // -------------------------------------------------------------------------
    // Crossed crossover settings must stay valid instead of reading outside the
    // filter's range.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 12.0f, 12.0f, 12.0f);
        setParameterValue (processor, ParamIDs::lowCrossover, 1000.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 800.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5f, 0.5);
        processAll (processor, buffer);

        const auto peak = maximumAbsoluteSample (buffer);
        check (std::isfinite (peak) && peak <= 3.0f,
               "crossed crossovers still produce a finite signal");
    }

    // -------------------------------------------------------------------------
    // Mono sessions are supported.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is a supported layout");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo())),
               "mismatched input and output layouts are rejected");

        setDrives (processor, 6.0f, 6.0f, 6.0f);
        prepare (processor, 1);

        auto buffer = makeSine (440.0, 0.5f, 0.5, defaultSampleRate, 1);
        processAll (processor, buffer);

        check (std::isfinite (maximumAbsoluteSample (buffer)) && rms (buffer, 0, 0, buffer.getNumSamples()) > 0.05,
               "a mono block is processed");
    }

    // -------------------------------------------------------------------------
    // State round trip.
    {
        MyFirstMultibandSaturatorAudioProcessor processor;
        setDrives (processor, 3.5f, 9.0f, 15.5f);
        setParameterValue (processor, ParamIDs::lowCrossover, 320.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 4200.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);
        setParameterValue (processor, ParamIDs::mix, 42.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandSaturatorAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto& tree = restored.getValueTreeState();

        check (approxEqual (tree.getRawParameterValue (ParamIDs::lowDrive)->load(), 3.5f, 1.0e-3f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::midDrive)->load(), 9.0f, 1.0e-3f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::highDrive)->load(), 15.5f, 1.0e-3f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::lowCrossover)->load(), 320.0f, 0.5f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::highCrossover)->load(), 4200.0f, 0.5f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::output)->load(), -3.0f, 1.0e-3f)
                   && approxEqual (tree.getRawParameterValue (ParamIDs::mix)->load(), 42.0f, 1.0e-3f),
               "the saved state restores every parameter");
    }

    return report();
}
