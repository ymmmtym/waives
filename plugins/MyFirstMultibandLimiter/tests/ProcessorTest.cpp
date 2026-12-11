// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultibandLimiterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandLimiterAudioProcessor& processor, double rate = sampleRate)
    {
        processor.setPlayConfigDetails (2, 2, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstMultibandLimiterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
            buffer.applyGain (amplitude);

        return buffer;
    }

    /** Largest difference between the output and the input shifted by the
        reported latency, so a timing shift and a level shift are both caught. */
    double maxDelayedError (const juce::AudioBuffer<float>& output,
                            const juce::AudioBuffer<float>& reference,
                            int latency,
                            int fromSample = 0)
    {
        double worst = 0.0;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
            for (int i = juce::jmax (fromSample, latency); i < output.getNumSamples(); ++i)
                worst = juce::jmax (worst, (double) std::abs (output.getSample (channel, i)
                                                              - reference.getSample (channel, i - latency)));

        return worst;
    }

    float peakAbsolute (const juce::AudioBuffer<float>& buffer, int fromSample = 0)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, fromSample,
                                                          buffer.getNumSamples() - fromSample));

        return peak;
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

    void setDefaults (MyFirstMultibandLimiterAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::lowCrossover, 150.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 4000.0f);
        setParameterValue (processor, ParamIDs::ceiling, -1.0f);
        setParameterValue (processor, ParamIDs::release, 120.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // A 5 ms lookahead at 48 kHz is 240 samples, and an impulse has to come out
    // exactly that late.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);

        const auto latency = processor.getLatencySamples();
        check (latency == 240, "5 ms of lookahead at 48 kHz reports 240 samples of latency");
        check (processor.getReportedLatencySamples() == latency,
               "the reported latency matches the one the plugin uses");

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();
        buffer.setSample (0, 1000, 0.5f);
        buffer.setSample (1, 1000, 0.5f);

        processAll (processor, buffer);

        int peakIndex = 0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i)) > std::abs (buffer.getSample (0, peakIndex)))
                peakIndex = i;

        check (std::abs (peakIndex - (1000 + latency)) <= 2,
               "the impulse leaves the limiter one lookahead late");
        check (std::abs (buffer.getSample (0, peakIndex) - 0.5f) < 0.02f,
               "an impulse below the ceiling keeps its level");
    }

    //==========================================================================
    // The ceiling is a brickwall for a full-scale sine, from the first sample.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);

        auto buffer = makeSine (440.0, 2.0, 1.0f);
        processAll (processor, buffer);

        const auto ceilingGain = juce::Decibels::decibelsToGain (-6.0f);
        const auto peak = peakAbsolute (buffer);

        check (peak <= ceilingGain + 1.0e-4f,
               "a 0 dBFS sine never exceeds a -6 dBFS ceiling");
        check (peak > ceilingGain - 0.1f,
               "the limiter uses the headroom it has instead of over-reducing");
    }

    //==========================================================================
    // Below the ceiling the limiter leaves the level alone (the Linkwitz-Riley
    // split shifts phase, so the check is on RMS rather than sample by sample).
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);

        auto buffer = makeSine (1000.0, 1.0, 0.25f);
        const auto inputRms = rmsDb (buffer, 0, 2400, 24000);

        processAll (processor, buffer);

        const auto outputRms = rmsDb (buffer, 0, 2400 + 240, 24000);

        check (std::abs (outputRms - inputRms) < 0.1,
               "audio below the ceiling keeps its level through the crossover");
    }

    //==========================================================================
    // Bypass is the input delayed by the reported latency, exactly.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade to dry takes 20 ms, so compare after it has settled.
        check (maxDelayedError (buffer, reference, processor.getLatencySamples(), 2400) < 1.0e-6,
               "host bypass is a pure delay, so it stays latency aligned");
    }

    //==========================================================================
    // Mix at 0 % is the delayed dry signal even while the limiter is working.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (maxDelayedError (buffer, reference, processor.getLatencySamples()) < 1.0e-6,
               "mix at 0 % is the delayed dry signal");
    }

    //==========================================================================
    // The output trim is applied to the limited signal only.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        auto buffer = makeSine (1000.0, 1.0, 0.1f);
        const auto inputRms = rmsDb (buffer, 0, 2400, 24000);

        processAll (processor, buffer);

        const auto outputRms = rmsDb (buffer, 0, 2400 + 240, 24000);

        check (std::abs ((outputRms - inputRms) - 6.0) < 0.1,
               "+6 dB on the output trim lifts a quiet signal by 6 dB");
    }

    //==========================================================================
    // The detector is linked: a loud left channel pulls the right one down by
    // the same amount, so the stereo image does not shift.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);

        auto buffer = makeSine (1000.0, 2.0, 1.0f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);   // right channel at -20 dB

        const auto rightInputRms = rmsDb (buffer, 1, 2400, 24000);

        processAll (processor, buffer);

        const auto rightOutputRms = rmsDb (buffer, 1, 2400 + 240, 24000);

        check (std::abs ((rightOutputRms - rightInputRms) + 6.0) < 0.5,
               "a linked detector attenuates the quiet channel by the loud channel's gain");
    }

    //==========================================================================
    // The bands are limited independently: a loud bass does not duck the highs.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);

        const auto totalSamples = (int) (sampleRate * 2.0);
        juce::AudioBuffer<float> buffer (2, totalSamples);

        const auto bassIncrement = 2.0 * juce::MathConstants<double>::pi * 60.0 / sampleRate;
        const auto highIncrement = 2.0 * juce::MathConstants<double>::pi * 12000.0 / sampleRate;

        // Bass in the left channel, a quiet 12 kHz tone in the right.
        for (int i = 0; i < totalSamples; ++i)
        {
            buffer.setSample (0, i, (float) std::sin (bassIncrement * i));
            buffer.setSample (1, i, (float) (0.02 * std::sin (highIncrement * i)));
        }

        auto reference = buffer;
        processAll (processor, buffer);

        // The same tone without the bass: the difference is the ducking the
        // limiter applies, not the crossover's own response.
        MyFirstMultibandLimiterAudioProcessor referenceProcessor;
        setDefaults (referenceProcessor);
        setParameterValue (referenceProcessor, ParamIDs::ceiling, -6.0f);
        prepare (referenceProcessor);
        reference.setSample (0, 0, 0.0f);
        reference.clear (0, 0, totalSamples);
        processAll (referenceProcessor, reference);

        const auto highOutputRms = rmsDb (buffer, 1, 2400 + 240, 24000);
        const auto highReferenceRms = rmsDb (reference, 1, 2400 + 240, 24000);

        // The final brickwall is broadband, so a little ducking is expected;
        // the point is that it is far smaller than the 6 dB the bass band takes.
        check (highOutputRms > highReferenceRms - 3.0,
               "a limited bass band ducks the high band far less than itself");
        check (peakAbsolute (buffer) <= juce::Decibels::decibelsToGain (-6.0f) + 1.0e-4f,
               "the summed bands still respect the ceiling");
    }

    //==========================================================================
    // The crossovers are sample-rate independent: 96 kHz behaves like 48 kHz.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        prepare (processor, 96000.0);
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::ceiling, -6.0f);

        auto buffer = makeSine (440.0, 2.0, 1.0f, 96000.0);
        processAll (processor, buffer);

        const auto ceilingGain = juce::Decibels::decibelsToGain (-6.0f);

        check (processor.getLatencySamples() == 480,
               "5 ms of lookahead at 96 kHz reports 480 samples of latency");
        check (peakAbsolute (buffer) <= ceilingGain + 1.0e-4f,
               "the ceiling holds at 96 kHz as well");
    }

    //==========================================================================
    // State round-trips through the parameter tree.
    {
        MyFirstMultibandLimiterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highCrossover, 6000.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandLimiterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto* parameter = restored.getValueTreeState().getParameter (ParamIDs::highCrossover);
        const auto value = parameter->convertFrom0to1 (parameter->getValue());

        check (std::abs (value - 6000.0f) < 1.0f, "the crossover frequency survives a state round-trip");
    }

    return report();
}
