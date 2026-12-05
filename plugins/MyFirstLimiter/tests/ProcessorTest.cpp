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

    void setParameterValue (MyFirstLimiterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLimiterAudioProcessor& processor, double rate = sampleRate)
    {
        processor.setPlayConfigDetails (2, 2, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstLimiterAudioProcessor& processor,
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

        if (amplitude != 1.0f)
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

    float peakAbsolute (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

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
}

int main()
{
    //==========================================================================
    // A 5 ms lookahead at 48 kHz is 240 samples, and an impulse has to come out
    // exactly that late.
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, 0.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        const auto latency = processor.getLatencySamples();
        check (latency == 240, "5 ms of lookahead at 48 kHz reports 240 samples of latency");
        check (processor.getReportedLatencySamples() == latency,
               "the reported latency matches what the audio thread uses");

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();
        buffer.setSample (0, 1000, 0.8f);
        buffer.setSample (1, 1000, 0.8f);

        processAll (processor, buffer);

        int peakIndex = 0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i)) > std::abs (buffer.getSample (0, peakIndex)))
                peakIndex = i;

        check (peakIndex == 1000 + latency, "the impulse leaves the limiter one lookahead late");
        check (std::abs (buffer.getSample (0, peakIndex) - 0.8f) < 1.0e-5f,
               "a signal below the ceiling keeps its level");
    }

    //==========================================================================
    // The ceiling is a brickwall: a full-scale sine cannot exceed it, from the
    // very first sample (the delay line starts empty, so there is no overshoot).
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, -6.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto buffer = makeSine (440.0, 2.0, 1.0f);
        processAll (processor, buffer);

        const auto ceilingGain = juce::Decibels::decibelsToGain (-6.0f);
        const auto peak = peakAbsolute (buffer);

        check (peak <= ceilingGain + 1.0e-6f,
               "a 0 dBFS sine never exceeds a -6 dBFS ceiling");
        check (peak > ceilingGain - 0.05f,
               "the limiter uses the headroom it has instead of over-reducing");
    }

    //==========================================================================
    // Below the ceiling the limiter is a pure delay, not just close to one.
    {
        MyFirstLimiterAudioProcessor processor;

        setParameterValue (processor, ParamIDs::ceiling, -6.0f);
        setParameterValue (processor, ParamIDs::lookahead, 3.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // prepareToPlay() latches the reported latency, so the lookahead has to
        // be in place before it runs; getLatencySamples() is what the check uses.
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (maxDelayedError (buffer, reference, processor.getLatencySamples()) < 1.0e-6,
               "audio below the ceiling passes through as a pure delay");
    }

    //==========================================================================
    // Mix at 0 % is the delayed dry signal, even while the limiter is working.
    {
        MyFirstLimiterAudioProcessor processor;

        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (maxDelayedError (buffer, reference, processor.getLatencySamples()) < 1.0e-6,
               "mix 0 % returns the delayed dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths, and
    // both keep the latency so the track does not move against the session.
    {
        MyFirstLimiterAudioProcessor processor;

        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (maxDelayedError (buffer, reference, processor.getLatencySamples()) < 1.0e-6,
               "the bypass parameter returns the delayed dry signal from the first sample");
    }

    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        // Settle the 20 ms bypass crossfade before measuring.
        auto warmup = makeSine (440.0, 0.2, 1.0f);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        const auto latency = processor.getLatencySamples();
        const auto settle = (int) (0.05 * sampleRate);

        check (maxDelayedError (buffer, reference, latency, settle) < 1.0e-6,
               "processBlockBypassed crossfades to the delayed dry signal");
    }

    //==========================================================================
    // A fast release lets a quiet passage recover sooner after a loud one.
    // (On a steady tone both settings hold the same ceiling, so the signal has
    // to drop below it for the release time to show.)
    {
        MyFirstLimiterAudioProcessor fast;
        MyFirstLimiterAudioProcessor slow;

        prepare (fast);
        prepare (slow);

        for (auto* processor : { &fast, &slow })
        {
            setParameterValue (*processor, ParamIDs::ceiling, -18.0f);
            setParameterValue (*processor, ParamIDs::lookahead, 1.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (fast, ParamIDs::release, 10.0f);
        setParameterValue (slow, ParamIDs::release, 1000.0f);

        juce::AudioBuffer<float> loud (2, (int) (sampleRate * 0.3));
        fillWithSine (loud, 440.0, sampleRate);

        juce::AudioBuffer<float> quiet (2, (int) (sampleRate * 0.5));
        fillWithSine (quiet, 440.0, sampleRate);
        quiet.applyGain (0.1f);

        juce::AudioBuffer<float> combined (2, loud.getNumSamples() + quiet.getNumSamples());

        for (int channel = 0; channel < 2; ++channel)
        {
            combined.copyFrom (channel, 0, loud, channel, 0, loud.getNumSamples());
            combined.copyFrom (channel, loud.getNumSamples(), quiet, channel, 0,
                               quiet.getNumSamples());
        }

        auto fastBuffer = combined;
        auto slowBuffer = combined;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        const auto start = (int) (sampleRate * 0.6);
        const auto length = fastBuffer.getNumSamples() - start;

        const auto fastLevel = rmsDb (fastBuffer, 0, start, length);
        const auto slowLevel = rmsDb (slowBuffer, 0, start, length);

        check (fastLevel > slowLevel + 3.0,
               "a fast release restores gain sooner than a slow one");
    }

    //==========================================================================
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, -12.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        auto buffer = makeSine (440.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 6.0f, "the meter reports the gain reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Latency follows the sample rate, and a lookahead change is published to
    // the host from the message thread rather than from the audio thread.
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor, 96000.0);

        setParameterValue (processor, ParamIDs::lookahead, 5.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 0.1, 0.5f);
        processAll (processor, buffer);

        check (processor.getReportedLatencySamples() == 480,
               "5 ms of lookahead at 96 kHz is 480 samples");

        processor.publishLatency();
        check (processor.getLatencySamples() == 480, "the host is told the new latency");

        setParameterValue (processor, ParamIDs::lookahead, 10.0f);

        auto second = makeSine (440.0, 0.1, 0.5f);
        processAll (processor, second);

        check (processor.getReportedLatencySamples() == 960,
               "the audio thread follows a lookahead change");

        processor.publishLatency();
        check (processor.getLatencySamples() == 960, "the new lookahead reaches the host");
    }

    //==========================================================================
    // Re-preparing at a new block size must not allocate on the audio thread
    // and must keep working.
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, -6.0f);
        setParameterValue (processor, ParamIDs::lookahead, 5.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, 96);
        processor.prepareToPlay (sampleRate, 96);

        auto buffer = makeSine (440.0, 0.5, 1.0f);

        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += 96)
        {
            const auto length = juce::jmin (96, buffer.getNumSamples() - start);
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }

        check (peakAbsolute (buffer) <= juce::Decibels::decibelsToGain (-6.0f) + 1.0e-6f,
               "the ceiling holds after a re-prepare with a smaller block size");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstLimiterAudioProcessor processor;

        for (const auto* id : { ParamIDs::lookahead, ParamIDs::release, ParamIDs::ceiling })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 1.0f, 9.96f, 19.99f, 20.0f, 99.94f, 999.99f, 1000.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstLimiterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceiling, -4.5f);
        setParameterValue (processor, ParamIDs::lookahead, 12.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstLimiterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* ceiling = restored.getValueTreeState().getParameter (ParamIDs::ceiling);
        auto* lookahead = restored.getValueTreeState().getParameter (ParamIDs::lookahead);

        check (std::abs (ceiling->convertFrom0to1 (ceiling->getValue()) + 4.5f) < 0.01f,
               "the ceiling survives a state round-trip");
        check (std::abs (lookahead->convertFrom0to1 (lookahead->getValue()) - 12.5f) < 0.01f,
               "the lookahead survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstLimiterAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstLimiterAudioProcessorEditor> editor (
            static_cast<MyFirstLimiterAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            auto* ceilingSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("ceilingSlider"));
            auto* lookaheadSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lookaheadSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (ceilingSlider != nullptr && lookaheadSlider != nullptr && mixSlider != nullptr,
                   "the ceiling, lookahead and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (ceilingSlider != nullptr && lookaheadSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::ceiling, -9.5f);
                setParameterValue (editorProcessor, ParamIDs::lookahead, 7.5f);

                check (std::abs (ceilingSlider->getValue() + 9.5) < 0.01,
                       "the ceiling parameter reaches its knob");
                check (std::abs (lookaheadSlider->getValue() - 7.5) < 0.01,
                       "the lookahead parameter reaches its knob");

                check (! ceilingSlider->getBounds().intersects (lookaheadSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
