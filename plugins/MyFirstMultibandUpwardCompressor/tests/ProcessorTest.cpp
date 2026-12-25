// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultibandUpwardCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandUpwardCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandUpwardCompressorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (float amplitude, double frequency, double seconds,
                                       int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        for (int channel = 0; channel < channels; ++channel)
            buffer.applyGain (channel, 0, buffer.getNumSamples(), amplitude);

        return buffer;
    }

    juce::AudioBuffer<float> makeSilence (double seconds, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        buffer.clear();
        return buffer;
    }

    /** RMS of the tail, so the 20 ms smoothing ramp does not pollute the number. */
    double tailRms (const juce::AudioBuffer<float>& buffer, double secondsFromEnd)
    {
        const auto first = juce::jmax (0, buffer.getNumSamples() - (int) (sampleRate * secondsFromEnd));

        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = first; i < buffer.getNumSamples(); ++i)
            {
                sum += (double) samples[i] * (double) samples[i];
                ++count;
            }
        }

        return count > 0 ? std::sqrt (sum / (double) count) : 0.0;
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
    //==========================================================================
    // With a ratio of 1:1 every gain stays at 0 dB, so the crossover has to
    // recombine flat. The series split makes the bands all-pass: the level is
    // preserved while the phase may move.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        prepare (processor);

        auto buffer = makeSine (0.3f, 440.0, 0.5);
        const auto inputRms = tailRms (buffer, 0.25);

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0.25) / inputRms);

        check (std::abs (gainDb) < 0.05,
               "ratio 1:1 keeps the crossover sum at unity gain");
    }

    //==========================================================================
    // Quiet material below the threshold is lifted.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 5.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeSine (0.005f, 100.0, 1.0);
        const auto inputRms = tailRms (buffer, 0.25);

        processAll (processor, buffer);

        const auto outputRms = tailRms (buffer, 0.25);

        check (inputRms > 0.002 && outputRms > 2.0 * inputRms,
               "quiet low-band material is lifted well above its input level");
        check (processor.getCurrentBoostDb (0) > 6.0f,
               "the low band reports the boost it is applying");
    }

    //==========================================================================
    // Material above the threshold keeps its level: upward compression only
    // acts below it.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto buffer = makeSine (0.5f, 1000.0, 1.0);
        const auto inputRms = tailRms (buffer, 0.25);

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0.25) / inputRms);

        check (std::abs (gainDb) < 0.5,
               "loud material is left at unity (upward compression only lifts below the threshold)");
    }

    //==========================================================================
    // The crossover decides which band reacts: a 60 Hz tone must lift the low
    // band only, a 10 kHz tone the high band only. The other bands sit more than
    // 35 dB down, so their detectors ignore the leakage instead of reporting a
    // huge boost on a signal they barely carry.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowCrossover, 200.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 2000.0f);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto lowTone = makeSine (0.01f, 60.0, 1.0);
        const auto lowToneInputRms = tailRms (lowTone, 0.25);
        processAll (processor, lowTone);

        check (processor.getCurrentBoostDb (0) > 6.0f,
               "a 60 Hz tone is lifted by the low band");
        check (processor.getCurrentBoostDb (1) < 1.0f,
               "a 60 Hz tone is not lifted by the mid band");
        check (processor.getCurrentBoostDb (2) < 1.0f,
               "a 60 Hz tone is not lifted by the high band");

        const auto lowToneGainDb = juce::Decibels::gainToDecibels (tailRms (lowTone, 0.25)
                                                                   / lowToneInputRms);

        check (std::abs (lowToneGainDb - processor.getCurrentBoostDb (0)) < 1.5f,
               "a 60 Hz tone gets the low band's boost, not a second lift from the mid band");

        // A fresh instance: the 60 Hz tone's low-band envelope is still
        // releasing, and it would lift the low band during the 10 kHz run.
        MyFirstMultibandUpwardCompressorAudioProcessor highToneProcessor;
        setParameterValue (highToneProcessor, ParamIDs::lowCrossover, 200.0f);
        setParameterValue (highToneProcessor, ParamIDs::highCrossover, 2000.0f);
        setParameterValue (highToneProcessor, ParamIDs::threshold, -30.0f);
        setParameterValue (highToneProcessor, ParamIDs::ratio, 4.0f);
        prepare (highToneProcessor);

        auto highTone = makeSine (0.01f, 10000.0, 1.0);
        processAll (highToneProcessor, highTone);

        check (highToneProcessor.getCurrentBoostDb (2) > 6.0f,
               "a 10 kHz tone is lifted by the high band");
        check (highToneProcessor.getCurrentBoostDb (1) < 1.0f,
               "a 10 kHz tone is not lifted by the mid band");
        check (highToneProcessor.getCurrentBoostDb (0) < 1.0f,
               "a 10 kHz tone is not lifted by the low band");
    }

    //==========================================================================
    // Output trim, mix and bypass.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (0.25f, 440.0, 0.5);
        const auto inputRms = tailRms (buffer, 0.25);

        processAll (processor, buffer);

        const auto gain = tailRms (buffer, 0.25) / inputRms;

        check (std::abs (gain - juce::Decibels::decibelsToGain (-6.0f)) < 0.01,
               "the output trim scales the processed signal");
    }

    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (0.005f, 100.0, 0.5);
        auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "a mix of 0 % passes the dry signal through unchanged");
    }

    //==========================================================================
    // Both bypass paths must be transparent. The parameter path is settled
    // before the measured block; the host path ramps down first.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (0.005f, 100.0, 0.5);
        auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "the bypass parameter passes the dry signal through unchanged");
    }

    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        prepare (processor);

        auto warmUp = makeSine (0.005f, 100.0, 0.3);
        processAll (processor, warmUp, true);

        auto buffer = makeSine (0.005f, 100.0, 0.5);
        auto dry = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "processBlockBypassed() passes the dry signal through unchanged");
    }

    //==========================================================================
    // Hostile input: silence, a full-scale square, and a mono layout must all
    // come out finite.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        prepare (processor, 1);

        auto silence = makeSilence (0.25, 1);
        processAll (processor, silence);

        check (allFinite (silence) && silence.getMagnitude (0, silence.getNumSamples()) < 1.0e-12f,
               "silence stays silent and finite on a mono layout");
    }

    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, (i / 8) % 2 == 0 ? 1.0f : -1.0f);

        processAll (processor, buffer);

        check (allFinite (buffer),
               "a full-scale square wave does not produce NaN or infinity");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 8.0f,
               "a full-scale square wave stays inside a sane level");
    }

    //==========================================================================
    // Crossovers that cross over must not break the filter maths.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowCrossover, 800.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 800.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto buffer = makeSine (0.1f, 300.0, 0.25);
        processAll (processor, buffer);

        check (allFinite (buffer),
               "overlapping crossovers are clamped instead of producing invalid coefficients");
    }

    //==========================================================================
    // The stereo image must survive: identical channels stay identical, because
    // every band detector is linked across channels.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 6.0f);
        prepare (processor);

        auto buffer = makeSine (0.01f, 200.0, 0.5);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (1, i, buffer.getSample (0, i));

        processAll (processor, buffer);

        auto maxDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maxDifference = juce::jmax (maxDifference,
                                        std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));

        check (maxDifference < 1.0e-6f,
               "identical channels stay identical because the band detectors are stereo linked");
    }

    //==========================================================================
    // Session state round-trips through the APVTS.
    {
        MyFirstMultibandUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highCrossover, 4500.0f);
        setParameterValue (processor, ParamIDs::threshold, -18.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandUpwardCompressorAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::highCrossover)->load()
                         - 4500.0f) < 1.0f,
               "the high crossover survives a session reload");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::threshold)->load()
                         + 18.0f) < 0.1f,
               "the threshold survives a session reload");
    }

    return report();
}
