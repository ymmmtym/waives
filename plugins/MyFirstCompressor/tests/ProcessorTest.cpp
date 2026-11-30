// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "CompressorCurve.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    void setParameterValue (MyFirstCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void configure (MyFirstCompressorAudioProcessor& processor,
                    float thresholdDb, float ratio, float attackMs, float releaseMs,
                    float kneeDb, float makeupDb, float mixPercent)
    {
        setParameterValue (processor, ParamIDs::threshold, thresholdDb);
        setParameterValue (processor, ParamIDs::ratio, ratio);
        setParameterValue (processor, ParamIDs::attack, attackMs);
        setParameterValue (processor, ParamIDs::release, releaseMs);
        setParameterValue (processor, ParamIDs::knee, kneeDb);
        setParameterValue (processor, ParamIDs::makeup, makeupDb);
        setParameterValue (processor, ParamIDs::mix, mixPercent);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }

    void processAll (MyFirstCompressorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int chunkSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double amplitude, double frequency,
                                       double seconds, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));

        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = (float) (amplitude * std::sin (increment * i));
        }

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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -200.0);
    }

    double peakToRmsDb (double amplitude) noexcept
    {
        return juce::Decibels::gainToDecibels (amplitude / std::sqrt (2.0), -200.0);
    }

    /** Runs a sine through the plugin and returns the steady-state level of the
        last 200 ms, which is past any attack or parameter smoothing. */
    double steadyStateLevelDb (MyFirstCompressorAudioProcessor& processor, double amplitude,
                               double rate, float thresholdDb, float ratio, float kneeDb,
                               float makeupDb)
    {
        processor.setPlayConfigDetails (2, 2, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
        configure (processor, thresholdDb, ratio, 1.0f, 100.0f, kneeDb, makeupDb, 100.0f);

        auto buffer = makeSine (amplitude, 1000.0, 1.0);

        processAll (processor, buffer, blockSize);

        const auto tail = (int) (rate * 0.2);
        return rmsDb (buffer, 0, buffer.getNumSamples() - tail, tail);
    }

    /** How much the plugin turned the signal down, in dB. */
    double steadyStateReductionDb (MyFirstCompressorAudioProcessor& processor, double amplitude,
                                   double rate, float thresholdDb, float ratio, float kneeDb,
                                   float makeupDb = 0.0f)
    {
        return peakToRmsDb (amplitude)
             - steadyStateLevelDb (processor, amplitude, rate, thresholdDb, ratio, kneeDb, makeupDb);
    }

    // The gain computer on its own: the numbers the processor should follow.
    void testGainComputer()
    {
        // Below the knee: no change.
        check (approxEqual (waives::compressor::gainChangeDb (-30.0f, -18.0f, 4.0f, 6.0f), 0.0f),
               "gain computer leaves a signal below the knee alone");

        // Well above a hard knee: slope is 1/ratio - 1.
        check (approxEqual (waives::compressor::gainChangeDb (-6.0f, -18.0f, 4.0f, 0.0f), -9.0f, 1.0e-4f),
               "hard knee above threshold reduces by 9 dB for 12 dB over at 4:1");

        // At the centre of a 12 dB knee the curve is half way into the slope.
        check (approxEqual (waives::compressor::gainChangeDb (-18.0f, -18.0f, 4.0f, 12.0f), -1.125f, 1.0e-4f),
               "soft knee gives 1.125 dB at the threshold with a 12 dB knee at 4:1");

        // The knee must be continuous with the hard curve at its top edge.
        const auto insideEdge = waives::compressor::gainChangeDb (-12.0f, -18.0f, 4.0f, 12.0f);
        const auto outsideEdge = waives::compressor::gainChangeDb (-12.0f, -18.0f, 4.0f, 0.0f);
        check (approxEqual (insideEdge, outsideEdge, 1.0e-4f),
               "soft knee meets the hard curve without a step");

        // A ratio of 1 is no compression at all, whatever the level.
        check (approxEqual (waives::compressor::gainChangeDb (0.0f, -40.0f, 1.0f, 6.0f), 0.0f),
               "ratio 1:1 never reduces");
    }

    void testStaticCurve()
    {
        MyFirstCompressorAudioProcessor processor;

        // -30 dBFS (peak) with a -18 dB threshold stays untouched.
        const auto quiet = steadyStateReductionDb (processor, 0.0316, sampleRate, -18.0f, 4.0f, 0.0f);
        check (std::abs (quiet) < 0.05,
               "a signal below the threshold is not reduced");

        // -6 dBFS peak is 12 dB over; at 4:1 that is 9 dB of reduction.
        const auto loud = steadyStateReductionDb (processor, 0.5, sampleRate, -18.0f, 4.0f, 0.0f);
        check (std::abs (loud - 9.0) < 0.3,
               "12 dB over the threshold at 4:1 gives 9 dB of reduction");

        // A soft knee reduces less at the threshold than a hard one, but more
        // than nothing.
        const auto softKnee = steadyStateReductionDb (processor, 0.1259, sampleRate, -18.0f, 4.0f, 12.0f);
        check (std::abs (softKnee - 1.125) < 0.3,
               "soft knee at the threshold gives the expected 1.125 dB");

        // More ratio means more reduction for the same input.
        const auto gentle = steadyStateReductionDb (processor, 0.5, sampleRate, -18.0f, 2.0f, 0.0f);
        check (std::abs (gentle - 6.0) < 0.3 && gentle < loud,
               "a lower ratio reduces less");
    }

    void testAttackAndRelease()
    {
        MyFirstCompressorAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        configure (processor, -18.0f, 4.0f, 5.0f, 200.0f, 0.0f, 0.0f, 100.0f);

        // A sudden -6 dBFS burst: the meter has to show reduction well inside
        // the first 100 ms.
        auto burst = makeSine (0.5, 1000.0, 0.1);
        processAll (processor, burst, blockSize);

        const auto reduction = processor.getGainReductionDb();
        check (reduction > 6.0f && reduction <= 9.5f,
               "gain reduction reaches the static curve after the attack");

        // After the burst stops, the release has to bring the gain back slowly
        // rather than instantly.
        auto silence = juce::AudioBuffer<float> (2, (int) (sampleRate * 0.05));
        silence.clear();
        processAll (processor, silence, blockSize);

        const auto afterRelease = processor.getGainReductionDb();
        check (afterRelease < reduction && afterRelease > 0.5f,
               "release returns the gain gradually");
    }

    void testStereoLink()
    {
        MyFirstCompressorAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        configure (processor, -18.0f, 4.0f, 1.0f, 100.0f, 0.0f, 0.0f, 100.0f);

        // Left is loud, right is 34 dB quieter. The linked detector must reduce
        // the right channel by the same amount as the left, or the image moves.
        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        auto loud = makeSine (0.5, 1000.0, 1.0);
        auto quiet = makeSine (0.01, 1000.0, 1.0);

        buffer.copyFrom (0, 0, loud, 0, 0, buffer.getNumSamples());
        buffer.copyFrom (1, 0, quiet, 0, 0, buffer.getNumSamples());

        processAll (processor, buffer, blockSize);

        const auto tail = (int) (sampleRate * 0.2);
        const auto leftDb = rmsDb (buffer, 0, buffer.getNumSamples() - tail, tail);
        const auto rightDb = rmsDb (buffer, 1, buffer.getNumSamples() - tail, tail);

        const auto leftReduction = -6.02 - leftDb;
        const auto rightReduction = -40.0 - rightDb;

        check (std::abs (leftReduction - rightReduction) < 0.2,
               "both channels get the same gain reduction from a linked detector");
        check (std::abs (leftDb - (-18.03)) < 0.3,
               "the loud channel lands on the static curve");
    }

    void testMixAndBypass()
    {
        MyFirstCompressorAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        configure (processor, -18.0f, 4.0f, 1.0f, 100.0f, 0.0f, 0.0f, 0.0f);
        // prepareToPlay() snaps the smoothers to the current values; without it
        // the first 20 ms would still ramp from the defaults.
        processor.prepareToPlay (sampleRate, blockSize);

        auto buffer = makeSine (0.5, 1000.0, 0.5);
        auto original = buffer;

        processAll (processor, buffer, blockSize);

        check (buffersMatch (buffer, original),
               "mix 0 % returns the input bit for bit");

        // Bypass through the parameter must also be an exact passthrough, since
        // the plugin reports zero latency.
        configure (processor, -18.0f, 4.0f, 1.0f, 100.0f, 0.0f, 0.0f, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        processor.prepareToPlay (sampleRate, blockSize);

        auto bypassed = makeSine (0.5, 1000.0, 0.5);
        original = bypassed;

        processAll (processor, bypassed, blockSize);

        check (buffersMatch (bypassed, original),
               "the bypass parameter returns the input bit for bit");

        // The host's bypass is a different code path.
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        auto hostBypassed = makeSine (0.5, 1000.0, 0.5);
        original = hostBypassed;

        juce::MidiBuffer midi;

        for (int start = 0; start < hostBypassed.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, hostBypassed.getNumSamples() - start);
            juce::AudioBuffer<float> view (hostBypassed.getArrayOfWritePointers(),
                                           hostBypassed.getNumChannels(), start, length);
            processor.processBlockBypassed (view, midi);
        }

        check (buffersMatch (hostBypassed, original),
               "the host bypass returns the input bit for bit");
    }

    void testMakeupAndMix()
    {
        MyFirstCompressorAudioProcessor processor;

        // Makeup 6 dB adds exactly 6 dB back to the compressed signal.
        const auto madeUp = steadyStateReductionDb (processor, 0.5, sampleRate, -18.0f, 4.0f, 0.0f, 6.0f);
        check (std::abs (madeUp - 3.0) < 0.3,
               "makeup gain adds back what the knob says");

        // Parallel mix at 50 % is half way between dry and compressed in linear
        // gain, so the level sits between the two.
        MyFirstCompressorAudioProcessor parallel;
        parallel.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        parallel.prepareToPlay (sampleRate, blockSize);
        configure (parallel, -18.0f, 4.0f, 1.0f, 100.0f, 0.0f, 0.0f, 50.0f);

        auto buffer = makeSine (0.5, 1000.0, 1.0);
        processAll (parallel, buffer, blockSize);

        const auto tail = (int) (sampleRate * 0.2);
        const auto reduction = peakToRmsDb (0.5) - rmsDb (buffer, 0, buffer.getNumSamples() - tail, tail);
        check (reduction > 0.5 && reduction < 9.0,
               "mix 50 % sits between the dry and the compressed level");
    }

    void testStateAndSampleRate()
    {
        MyFirstCompressorAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        configure (processor, -24.0f, 8.0f, 3.0f, 200.0f, 4.0f, 5.0f, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCompressorAudioProcessor restored;
        restored.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* parameter = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        check (parameter != nullptr
                   && std::abs (parameter->convertFrom0to1 (parameter->getValue()) - (-24.0f)) < 0.01f,
               "state round-trip restores the threshold");

        // The static curve is defined in dB, so it must not move with the rate.
        MyFirstCompressorAudioProcessor lowRate;
        MyFirstCompressorAudioProcessor highRate;
        const auto at48k = steadyStateReductionDb (lowRate, 0.5, 48000.0, -18.0f, 4.0f, 0.0f);
        const auto at96k = steadyStateReductionDb (highRate, 0.5, 96000.0, -18.0f, 4.0f, 0.0f);
        check (std::abs (at48k - at96k) < 0.3,
               "gain reduction is the same at 48 kHz and 96 kHz");
    }

    void testFactoryPresets()
    {
        MyFirstCompressorAudioProcessor processor;
        check (processor.getNumPrograms() >= 5, "the plugin ships with factory presets");

        processor.setCurrentProgram (4);
        check (processor.getCurrentProgram() == 4, "selecting a preset updates the program index");
        check (processor.getProgramName (4) == "Fast limiter", "the preset names are readable");
    }

    void testSilenceAndExtremes()
    {
        MyFirstCompressorAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        configure (processor, -60.0f, 20.0f, 0.1f, 10.0f, 24.0f, 24.0f, 100.0f);

        auto silence = juce::AudioBuffer<float> (2, blockSize * 4);
        silence.clear();
        processAll (processor, silence, blockSize);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-9f;

        check (allZero, "silence stays silent at the most extreme settings");

        auto loud = makeSine (1.0, 100.0, 0.2);
        processAll (processor, loud, blockSize);

        bool finite = true;

        for (int channel = 0; channel < loud.getNumChannels(); ++channel)
            for (int i = 0; i < loud.getNumSamples(); ++i)
                finite = finite && std::isfinite (loud.getSample (channel, i));

        check (finite, "full-scale input at 20:1 stays finite");
    }
}

int main()
{
    testGainComputer();
    testStaticCurve();
    testAttackAndRelease();
    testStereoLink();
    testMixAndBypass();
    testMakeupAndMix();
    testStateAndSampleRate();
    testFactoryPresets();
    testSilenceAndExtremes();

    return report();
}
