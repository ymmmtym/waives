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

    void setParameterValue (MyFirstLoudnessControlAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLoudnessControlAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstLoudnessControlAudioProcessor& processor,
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

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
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

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    void configure (MyFirstLoudnessControlAudioProcessor& processor,
                    float volumeDb,
                    float amountPercent,
                    float bypass = 0.0f)
    {
        prepare (processor);
        setParameterValue (processor, ParamIDs::volume, volumeDb);
        setParameterValue (processor, ParamIDs::amount, amountPercent);
        setParameterValue (processor, ParamIDs::bypass, bypass);
    }

    /** Runs the sine long enough for both the parameter ramps and the filter
        state to settle, then returns the tail level of a fresh buffer. */
    double measuredLevelDb (MyFirstLoudnessControlAudioProcessor& processor,
                            double frequency,
                            bool hostBypass = false)
    {
        auto warmup = makeSine (frequency, 0.3);
        processAll (processor, warmup, hostBypass);

        auto buffer = makeSine (frequency, 0.5);
        processAll (processor, buffer, hostBypass);

        return tailRmsDb (buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // At 0 dB the plugin must be a true bypass, not merely a unity-gain filter:
    // the shelves are replaced by identity coefficients and their state is
    // cleared.
    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, 0.0f, 100.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 dB passes the signal through bit-exactly");
    }

    //==========================================================================
    // Amount 0 % turns the compensation off entirely, so the plugin is a plain
    // volume control and the level change is exactly the requested gain.
    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, -12.0f, 0.0f);

        auto reference = makeSine (440.0, 0.5);
        const auto referenceDb = tailRmsDb (reference, 0);
        const auto outputDb = measuredLevelDb (processor, 440.0);

        check (std::abs ((outputDb - referenceDb) + 12.0) < 0.05,
               "-12 dB with amount 0 is exactly -12 dB of gain");
    }

    //==========================================================================
    // As the volume drops, the low shelf lifts the bass relative to the mids.
    // At -24 dB with full amount the low shelf target is +7.2 dB.
    {
        MyFirstLoudnessControlAudioProcessor lowProcessor;
        configure (lowProcessor, -24.0f, 100.0f);
        const auto lowDb = measuredLevelDb (lowProcessor, 100.0);

        MyFirstLoudnessControlAudioProcessor midProcessor;
        configure (midProcessor, -24.0f, 100.0f);
        const auto midDb = measuredLevelDb (midProcessor, 1000.0);

        const auto liftDb = lowDb - midDb;

        check (liftDb > 4.5 && liftDb < 8.5,
               "at -24 dB the 100 Hz band is lifted several dB over 1 kHz");
    }

    //==========================================================================
    // The high shelf does the same above 4 kHz, with half the low-shelf range.
    {
        MyFirstLoudnessControlAudioProcessor highProcessor;
        configure (highProcessor, -24.0f, 100.0f);
        const auto highDb = measuredLevelDb (highProcessor, 10000.0);

        MyFirstLoudnessControlAudioProcessor midProcessor;
        configure (midProcessor, -24.0f, 100.0f);
        const auto midDb = measuredLevelDb (midProcessor, 1000.0);

        const auto liftDb = highDb - midDb;

        check (liftDb > 1.5 && liftDb < 5.0,
               "at -24 dB the 10 kHz band is lifted over 1 kHz");
    }

    //==========================================================================
    // With amount at 0 % the shelves stay flat even at a low volume, so the
    // bass and the mids fall by the same amount.
    {
        MyFirstLoudnessControlAudioProcessor lowProcessor;
        configure (lowProcessor, -24.0f, 0.0f);
        const auto lowDb = measuredLevelDb (lowProcessor, 100.0);

        MyFirstLoudnessControlAudioProcessor midProcessor;
        configure (midProcessor, -24.0f, 0.0f);
        const auto midDb = measuredLevelDb (midProcessor, 1000.0);

        check (std::abs (lowDb - midDb) < 0.2,
               "amount 0 keeps the spectrum flat at a low volume");
    }

    //==========================================================================
    // Compensation is one-sided: above 0 dB the contour does not cut the bass
    // or the highs.
    {
        MyFirstLoudnessControlAudioProcessor lowProcessor;
        configure (lowProcessor, 6.0f, 100.0f);
        const auto lowDb = measuredLevelDb (lowProcessor, 100.0);

        MyFirstLoudnessControlAudioProcessor midProcessor;
        configure (midProcessor, 6.0f, 100.0f);
        const auto midDb = measuredLevelDb (midProcessor, 1000.0);

        check (std::abs (lowDb - midDb) < 0.2,
               "above 0 dB the shelves stay flat");
    }

    //==========================================================================
    // Both bypass paths must return the untouched dry signal, even with a
    // large volume cut dialled in.
    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, -20.0f, 100.0f, 1.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        // Warm up the crossfade while the parameter bypass is engaged.
        auto warmup = makeSine (440.0, 0.3);
        processAll (processor, warmup);

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, -20.0f, 100.0f, 0.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        auto warmup = makeSine (440.0, 0.3);
        processAll (processor, warmup, true);

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "the host bypass returns the dry signal");
    }

    //==========================================================================
    // Silence in, silence out, including with the shelves active.
    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, -30.0f, 100.0f);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();

        processAll (processor, buffer);

        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        check (peak < 1.0e-9f, "silence stays silent");
    }

    //==========================================================================
    // The two channels share the same settings and filters, so identical input
    // stays identical.
    {
        MyFirstLoudnessControlAudioProcessor processor;
        configure (processor, -18.0f, 80.0f);

        auto buffer = makeSine (120.0, 0.5);
        processAll (processor, buffer);

        auto difference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            difference = juce::jmax (difference,
                                     std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));

        check (difference < 1.0e-6f, "the channels are processed identically");
    }

    //==========================================================================
    // The state round-trips through the host's save / restore path.
    {
        MyFirstLoudnessControlAudioProcessor saved;
        prepare (saved);
        setParameterValue (saved, ParamIDs::volume, -18.0f);
        setParameterValue (saved, ParamIDs::amount, 40.0f);
        setParameterValue (saved, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        saved.getStateInformation (state);

        MyFirstLoudnessControlAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto readValue = [] (MyFirstLoudnessControlAudioProcessor& processor,
                             const char* parameterID)
        {
            auto* parameter = processor.getValueTreeState().getParameter (parameterID);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (readValue (restored, ParamIDs::volume) + 18.0f) < 0.06f,
               "the saved volume is restored");
        check (std::abs (readValue (restored, ParamIDs::amount) - 40.0f) < 0.6f,
               "the saved amount is restored");
        check (readValue (restored, ParamIDs::bypass) > 0.5f,
               "the saved bypass is restored");
    }

    return report();
}
