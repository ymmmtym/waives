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
    constexpr int latency = waives::declicker::ClickRepairer::latencySamples;

    void setParameterValue (MyFirstDeclickerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeclickerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeclickerAudioProcessor& processor,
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

    /** True when `output` is `input` delayed by `delay` samples, with silence
        filling the start. */
    bool matchesDelayed (const juce::AudioBuffer<float>& output,
                         const juce::AudioBuffer<float>& input,
                         int delay,
                         float tolerance = 1.0e-6f)
    {
        if (output.getNumChannels() != input.getNumChannels()
            || output.getNumSamples() != input.getNumSamples())
            return false;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
        {
            for (int i = 0; i < output.getNumSamples(); ++i)
            {
                const auto expected = i >= delay ? input.getSample (channel, i - delay) : 0.0f;
                const auto actual = output.getSample (channel, i);

                if (! std::isfinite (actual) || std::abs (actual - expected) > tolerance)
                    return false;
            }
        }

        return true;
    }

    float peakAround (const juce::AudioBuffer<float>& buffer, int channel,
                      int start, int length)
    {
        auto peak = 0.0f;

        for (int i = start; i < start + length && i < buffer.getNumSamples(); ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    /** A sine burst that starts at full amplitude, so the onset is a step out of
        digital silence. */
    juce::AudioBuffer<float> makeBurst (int onset, int length, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, onset + length + 2000);
        buffer.clear();

        const auto increment = 2.0 * juce::MathConstants<double>::pi * 1000.0 / sampleRate;

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < length; ++i)
                samples[onset + i] = amplitude * (float) std::sin (increment * i
                                                                   + juce::MathConstants<double>::halfPi);
        }

        return buffer;
    }
}

//==============================================================================
int main()
{
    //==========================================================================
    // The detector needs the samples after the damage, so the plugin must tell
    // the host how late it is.
    {
        MyFirstDeclickerAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == latency,
               "the reported latency is the look-ahead window");
    }

    //==========================================================================
    // Mix at 0 % is the delayed input, sample for sample.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        const auto input = makeSine (440.0, 0.25);
        auto buffer = input;

        processAll (processor, buffer);

        check (matchesDelayed (buffer, input, latency),
               "mix at 0 % is the delayed input");
    }

    //==========================================================================
    // A single damaged sample in digital silence is replaced by silence.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 10.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4000);
        buffer.clear();
        buffer.setSample (0, 1000, 0.8f);
        buffer.setSample (1, 1000, -0.8f);

        processAll (processor, buffer);

        check (peakAround (buffer, 0, 900, 300) < 0.02f
                   && peakAround (buffer, 1, 900, 300) < 0.02f,
               "an isolated impulse is removed");
        check (processor.getRepairedCount() == 2,
               "the impulse is counted once per channel");
    }

    //==========================================================================
    // A clean tone must not be touched: no repair, no level change.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 6.0f);
        prepare (processor);

        const auto input = makeSine (1000.0, 0.5, 0.5f);
        auto buffer = input;

        processAll (processor, buffer);

        check (processor.getRepairedCount() == 0,
               "a clean 1 kHz tone triggers no repair");
        check (matchesDelayed (buffer, input, latency),
               "a clean 1 kHz tone comes out unchanged");
    }

    //==========================================================================
    // Bass notes hold the detector's reference level through the whole cycle.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 6.0f);
        prepare (processor);

        const auto input = makeSine (50.0, 0.5, 0.5f);
        auto buffer = input;

        processAll (processor, buffer);

        check (processor.getRepairedCount() == 0,
               "a 50 Hz tone does not trip the detector between its peaks");
    }

    //==========================================================================
    // A click riding on a tone is pulled back to the tone's own level.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.3, 0.3f);
        buffer.addSample (0, 5000, 1.2f);
        buffer.addSample (1, 5000, 1.2f);

        processAll (processor, buffer);

        check (processor.getRepairedCount() >= 2,
               "a click on top of a tone is detected");
        check (peakAround (buffer, 0, 5000 + latency - 10, 20) < 0.32f,
               "the click is pulled back to the tone level");
    }

    //==========================================================================
    // A note starting at full amplitude is an attack, not a click.
    {
        MyFirstDeclickerAudioProcessor processor;
        prepare (processor);

        const auto input = makeBurst (500, 2000);
        auto buffer = input;

        processAll (processor, buffer);

        check (processor.getRepairedCount() == 0,
               "a hard note onset is not mistaken for a click");
        check (matchesDelayed (buffer, input, latency),
               "a hard note onset is passed through unchanged");
    }

    //==========================================================================
    // Both bypass routes pass the delayed signal through untouched.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        const auto input = makeSine (440.0, 0.25);
        auto buffer = input;

        processAll (processor, buffer);
        check (matchesDelayed (buffer, input, latency),
               "the bypass parameter passes the delayed signal through");

        MyFirstDeclickerAudioProcessor hostProcessor;
        prepare (hostProcessor);
        auto hostBuffer = makeSine (440.0, 0.25);
        processAll (hostProcessor, hostBuffer, true);
        check (matchesDelayed (hostBuffer, input, latency),
               "the host bypass passes the delayed signal through");
    }

    //==========================================================================
    // The channels keep their own detector state.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 6.0f);
        prepare (processor);

        const auto input = makeSine (300.0, 0.2, 0.25f);
        auto buffer = input;
        buffer.setSample (0, 4000, 0.9f);

        processAll (processor, buffer);

        bool rightUntouched = true;

        for (int i = latency; i < buffer.getNumSamples(); ++i)
            rightUntouched = rightUntouched
                             && approxEqual (buffer.getSample (1, i),
                                             input.getSample (1, i - latency), 1.0e-6f);

        check (rightUntouched, "a click in the left channel leaves the right alone");
        check (peakAround (buffer, 0, 4000 + latency - 10, 20) < 0.26f,
               "the left-channel click is removed");
    }

    //==========================================================================
    // Silence stays silent, and extreme settings stay finite.
    {
        MyFirstDeclickerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::maxLength, 32.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, 2000);
        silence.clear();
        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");

        auto loud = makeSine (1000.0, 0.2, 0.99f);
        const auto reference = loud;

        processAll (processor, loud);

        check (matchesDelayed (loud, reference, latency, 2.0e-5f),
               "a full-scale tone is left unchanged");
    }

    return report();
}
