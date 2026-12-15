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

    void setParameterValue (MyFirstSidechainFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSidechainFilterAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstSidechainFilterAudioProcessor& processor,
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

    struct Settings
    {
        float highPass = 80.0f;
        float highPassQ = 0.71f;
        float lowPass = 18000.0f;
        float lowPassQ = 0.71f;
        float output = 0.0f;
        double rate = sampleRate;
    };

    double measureGainDb (const Settings& settings, double frequency)
    {
        MyFirstSidechainFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highPass, settings.highPass);
        setParameterValue (processor, ParamIDs::highPassQ, settings.highPassQ);
        setParameterValue (processor, ParamIDs::lowPass, settings.lowPass);
        setParameterValue (processor, ParamIDs::lowPassQ, settings.lowPassQ);
        setParameterValue (processor, ParamIDs::output, settings.output);

        prepare (processor, settings.rate);

        auto buffer = makeSine (frequency, 0.5, 0.25f, settings.rate);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // The default corners sit outside the musical range, so a mid tone passes.
    {
        const auto gain = measureGainDb (Settings {}, 1000.0);

        check (std::abs (gain) < 0.5, "the default key path is flat at 1 kHz");
    }

    //==========================================================================
    // The high pass removes the rumble a compressor should not react to.
    {
        Settings settings;
        settings.highPass = 500.0f;
        settings.highPassQ = 0.71f;

        const auto low  = measureGainDb (settings, 80.0);
        const auto high = measureGainDb (settings, 5000.0);

        check (low < -30.0, "a 500 Hz high pass rejects 80 Hz by more than 30 dB");
        check (std::abs (high) < 0.5, "the same high pass leaves 5 kHz untouched");
    }

    //==========================================================================
    // The low pass removes cymbal and sibilance bleed from the key.
    {
        Settings settings;
        settings.lowPass = 2000.0f;
        settings.lowPassQ = 0.71f;

        const auto low  = measureGainDb (settings, 500.0);
        const auto high = measureGainDb (settings, 10000.0);

        check (high < -30.0, "a 2 kHz low pass rejects 10 kHz by more than 30 dB");
        check (std::abs (low) < 0.5, "the same low pass leaves 500 Hz untouched");
    }

    //==========================================================================
    // The Q controls peak at the corner, which is how a key is focused on one
    // instrument without moving the corner frequency.
    {
        Settings resonant;
        resonant.highPass = 500.0f;
        resonant.highPassQ = 4.0f;

        Settings gentle;
        gentle.highPass = 500.0f;
        gentle.highPassQ = 0.71f;

        const auto resonantGain = measureGainDb (resonant, 500.0);
        const auto gentleGain   = measureGainDb (gentle, 500.0);

        check (resonantGain > 9.0, "Q 4 puts about 12 dB of peak on the corner");
        check (gentleGain > -4.0 && gentleGain < -2.0,
               "Q 0.71 sits at the -3 dB point of the corner");
        check (resonantGain - gentleGain > 12.0, "the Q control changes the corner by over 12 dB");
    }

    //==========================================================================
    // The output trim is independent of the filtering.
    {
        Settings settings;
        settings.output = 6.0f;

        const auto gain = measureGainDb (settings, 1000.0);

        check (gain > 5.9 && gain < 6.1, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstSidechainFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highPass, 500.0f);
        setParameterValue (processor, ParamIDs::lowPass, 2000.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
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
    // Silence stays silent and finite.
    {
        MyFirstSidechainFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highPass, 2000.0f);
        setParameterValue (processor, ParamIDs::highPassQ, 4.0f);
        setParameterValue (processor, ParamIDs::lowPass, 500.0f);
        setParameterValue (processor, ParamIDs::lowPassQ, 4.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // A crossed-over pair (high pass above the low pass) is a band stop, not a
    // blown-up filter.
    {
        Settings settings;
        settings.highPass = 2000.0f;
        settings.highPassQ = 4.0f;
        settings.lowPass = 500.0f;
        settings.lowPassQ = 4.0f;

        MyFirstSidechainFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highPass, settings.highPass);
        setParameterValue (processor, ParamIDs::highPassQ, settings.highPassQ);
        setParameterValue (processor, ParamIDs::lowPass, settings.lowPass);
        setParameterValue (processor, ParamIDs::lowPassQ, settings.lowPassQ);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.25f);

        processAll (processor, buffer);

        auto finite = true;
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "a crossed-over high/low pass pair stays finite");
        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) < -20.0,
               "the crossed-over pair removes the 1 kHz tone");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstSidechainFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highPass, 500.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 80.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        check (gainDb (reference, buffer, 0) < -30.0, "mono input is filtered");
    }

    //==========================================================================
    // The corners follow the session sample rate.
    {
        Settings settings;
        settings.highPass = 500.0f;
        settings.rate = 96000.0;

        const auto low  = measureGainDb (settings, 80.0);
        const auto high = measureGainDb (settings, 5000.0);

        check (low < -30.0, "the high pass rejects 80 Hz at 96 kHz too");
        check (std::abs (high) < 0.5, "the passband is flat at 96 kHz too");
    }

    return report();
}
