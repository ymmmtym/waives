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

    void setParameterValue (MyFirstPultecEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPultecEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstPultecEQAudioProcessor& processor,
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
        float lowBoostGain = 0.0f;
        float lowCutGain   = 0.0f;
        float highBoostGain = 0.0f;
        float highCutGain  = 0.0f;
        float bandwidth    = 5.0f;
        float drive        = 0.0f;
        float output       = 0.0f;
        int   lowBoostFrequency = 2;    // 60 Hz
        int   lowCutFrequency   = 2;    // 60 Hz
        int   highBoostFrequency = 3;   // 10 kHz
        int   highCutFrequency   = 1;   // 10 kHz
    };

    void applySettings (MyFirstPultecEQAudioProcessor& processor, const Settings& settings)
    {
        setParameterValue (processor, ParamIDs::lowBoostGain, settings.lowBoostGain);
        setParameterValue (processor, ParamIDs::lowCutGain, settings.lowCutGain);
        setParameterValue (processor, ParamIDs::highBoostGain, settings.highBoostGain);
        setParameterValue (processor, ParamIDs::highCutGain, settings.highCutGain);
        setParameterValue (processor, ParamIDs::highBandwidth, settings.bandwidth);
        setParameterValue (processor, ParamIDs::drive, settings.drive);
        setParameterValue (processor, ParamIDs::output, settings.output);
        setParameterValue (processor, ParamIDs::lowBoostFrequency, (float) settings.lowBoostFrequency);
        setParameterValue (processor, ParamIDs::lowCutFrequency, (float) settings.lowCutFrequency);
        setParameterValue (processor, ParamIDs::highBoostFrequency, (float) settings.highBoostFrequency);
        setParameterValue (processor, ParamIDs::highCutFrequency, (float) settings.highCutFrequency);
    }

    double measureGainDb (const Settings& settings, double frequency,
                          double rate = sampleRate)
    {
        MyFirstPultecEQAudioProcessor processor;
        applySettings (processor, settings);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor, rate);

        auto buffer = makeSine (frequency, 0.5, 0.25f, rate);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }

    // Residual after subtracting the least-squares fundamental, as a ratio of
    // the fundamental. Zero for a perfectly linear path.
    double distortionRatio (const juce::AudioBuffer<float>& buffer, double frequency,
                            double rate = sampleRate)
    {
        const auto* samples = buffer.getReadPointer (0);
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / rate;

        double sumSin = 0.0, sumCos = 0.0;

        for (int i = 0; i < length; ++i)
        {
            sumSin += (double) samples[start + i] * std::sin (increment * i);
            sumCos += (double) samples[start + i] * std::cos (increment * i);
        }

        const auto sineAmplitude = 2.0 * sumSin / (double) length;
        const auto cosineAmplitude = 2.0 * sumCos / (double) length;

        double residual = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto fitted = sineAmplitude * std::sin (increment * i)
                                + cosineAmplitude * std::cos (increment * i);
            const auto difference = (double) samples[start + i] - fitted;
            residual += difference * difference;
        }

        const auto fundamentalRms = std::sqrt (sineAmplitude * sineAmplitude
                                               + cosineAmplitude * cosineAmplitude) / std::sqrt (2.0);

        if (fundamentalRms <= 0.0)
            return 0.0;

        return std::sqrt (residual / (double) length) / fundamentalRms;
    }
}

int main()
{
    //==========================================================================
    // Flat is exactly identity, drive and output included.
    {
        MyFirstPultecEQAudioProcessor processor;
        applySettings (processor, Settings {});
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a flat setting is a bit-exact pass-through");
    }

    //==========================================================================
    // Low boost alone lifts the bottom and leaves the top alone.
    {
        Settings settings;
        settings.lowBoostGain = 12.0f;

        const auto low  = measureGainDb (settings, 30.0);
        const auto mid  = measureGainDb (settings, 1000.0);

        check (low > 9.0, "+12 dB low boost lifts 30 Hz by more than 9 dB");
        check (std::abs (mid) < 0.5, "the low boost leaves 1 kHz alone");
    }

    //==========================================================================
    // Low attenuation alone drops the bottom.
    {
        Settings settings;
        settings.lowCutGain = 12.0f;

        const auto low = measureGainDb (settings, 30.0);
        const auto mid = measureGainDb (settings, 1000.0);

        check (low < -8.0 && low > -12.5, "-12 dB low attenuation drops 30 Hz by about 10 dB");
        check (std::abs (mid) < 0.5, "the low attenuation leaves 1 kHz alone");
    }

    //==========================================================================
    // The Pultec trick: boost and attenuate at the same corner leave a small
    // lift below the corner and a dip just above it.
    {
        Settings settings;
        settings.lowBoostGain = 12.0f;
        settings.lowCutGain = 12.0f;

        const auto below = measureGainDb (settings, 30.0);
        const auto above = measureGainDb (settings, 150.0);
        const auto farAbove = measureGainDb (settings, 1000.0);

        check (below > 0.0, "both low controls together still lift the bottom");
        check (above < -1.0, "the same settings dip just above the corner");
        check (below - above > 2.0, "the low band has a bump below and a dip above");
        check (std::abs (farAbove) < 0.5, "the low band is gone by 1 kHz");
    }

    //==========================================================================
    // High boost lifts the top and its bandwidth control changes how far down
    // the shelf reaches.
    {
        Settings settings;
        settings.highBoostGain = 12.0f;

        const auto atCorner = measureGainDb (settings, 10000.0);
        const auto high     = measureGainDb (settings, 15000.0);
        const auto low      = measureGainDb (settings, 1000.0);

        check (atCorner > 4.0 && atCorner < 8.0, "+12 dB high boost is about +6 dB at the corner");
        check (high > 6.5, "the high boost reaches full gain above the corner");
        check (std::abs (low) < 0.5, "the high boost leaves 1 kHz alone");

        Settings wide = settings;
        wide.bandwidth = 0.0f;

        Settings narrow = settings;
        narrow.bandwidth = 10.0f;

        const auto wideMid   = measureGainDb (wide, 5000.0);
        const auto narrowMid = measureGainDb (narrow, 5000.0);

        check (wideMid - narrowMid > 1.5, "a wider bandwidth reaches further down from the corner");
    }

    //==========================================================================
    // High attenuation drops the top only.
    {
        Settings settings;
        settings.highCutGain = 12.0f;

        const auto top = measureGainDb (settings, 20000.0);
        const auto low = measureGainDb (settings, 1000.0);

        check (top < -9.0, "-12 dB high attenuation drops 20 kHz by more than 9 dB");
        check (std::abs (low) < 0.5, "the high attenuation leaves 1 kHz alone");
    }

    //==========================================================================
    // The output trim is independent of the bands.
    {
        Settings settings;
        settings.output = 6.0f;

        const auto gain = measureGainDb (settings, 1000.0);

        check (gain > 5.9 && gain < 6.1, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Drive adds harmonics and 0 dB is still exactly linear.
    {
        Settings clean;
        clean.drive = 0.0f;

        MyFirstPultecEQAudioProcessor cleanProcessor;
        applySettings (cleanProcessor, clean);
        prepare (cleanProcessor);

        auto cleanBuffer = makeSine (1000.0, 0.5, 0.5f);
        processAll (cleanProcessor, cleanBuffer);

        check (distortionRatio (cleanBuffer, 1000.0) < 1.0e-4,
               "0 dB drive leaves the signal linear");

        Settings driven;
        driven.drive = 12.0f;

        MyFirstPultecEQAudioProcessor drivenProcessor;
        applySettings (drivenProcessor, driven);
        prepare (drivenProcessor);

        auto drivenBuffer = makeSine (1000.0, 0.5, 0.5f);
        processAll (drivenProcessor, drivenBuffer);

        check (distortionRatio (drivenBuffer, 1000.0) > 0.01,
               "+12 dB drive adds audible harmonics");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        Settings settings;
        settings.lowBoostGain = 12.0f;
        settings.highBoostGain = 12.0f;
        settings.output = 6.0f;

        MyFirstPultecEQAudioProcessor processor;
        applySettings (processor, settings);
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
        Settings settings;
        settings.lowBoostGain = 15.0f;
        settings.highBoostGain = 15.0f;
        settings.drive = 12.0f;
        settings.output = 12.0f;

        MyFirstPultecEQAudioProcessor processor;
        applySettings (processor, settings);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Mono is supported.
    {
        Settings settings;
        settings.highBoostGain = 12.0f;

        MyFirstPultecEQAudioProcessor processor;
        applySettings (processor, settings);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 15000.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        check (gainDb (reference, buffer, 0) > 4.0, "mono input is equalised");
    }

    //==========================================================================
    // The shelves follow the session sample rate.
    {
        Settings settings;
        settings.highBoostGain = 12.0f;

        const auto atNinetySix = measureGainDb (settings, 10000.0, 96000.0);

        check (atNinetySix > 4.0 && atNinetySix < 8.0, "the high boost is the same at 96 kHz");
    }

    //==========================================================================
    // The state round-trips, so a session reload keeps the settings.
    {
        MyFirstPultecEQAudioProcessor processor;
        Settings settings;
        settings.lowBoostGain = 7.5f;
        settings.highCutGain = 4.25f;
        settings.highBoostFrequency = 5;   // 16 kHz
        applySettings (processor, settings);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstPultecEQAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* lowBoost = restored.getValueTreeState().getParameter (ParamIDs::lowBoostGain);
        auto* highCut = restored.getValueTreeState().getParameter (ParamIDs::highCutGain);
        auto* corner = restored.getValueTreeState().getParameter (ParamIDs::highBoostFrequency);

        check (std::abs (lowBoost->convertFrom0to1 (lowBoost->getValue()) - 7.5f) < 0.01f,
               "the low boost survives a state round-trip");
        check (std::abs (highCut->convertFrom0to1 (highCut->getValue()) - 4.25f) < 0.01f,
               "the high attenuation survives a state round-trip");
        check (std::abs (corner->convertFrom0to1 (corner->getValue()) - 5.0f) < 0.01f,
               "the high corner choice survives a state round-trip");
    }

    return report();
}
