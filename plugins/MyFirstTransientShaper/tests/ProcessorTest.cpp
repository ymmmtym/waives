// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <initializer_list>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTransientShaperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTransientShaperAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTransientShaperAudioProcessor& processor,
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

    // Silence, then a short tone, then silence: the onset is the only transient.
    juce::AudioBuffer<float> makeBurst (double seconds = 0.5, double leadIn = 0.1,
                                        double burstSeconds = 0.05)
    {
        auto buffer = makeSine (220.0, seconds);
        const auto onset = (int) (sampleRate * leadIn);
        const auto length = (int) (sampleRate * burstSeconds);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            buffer.applyGain (channel, 0, onset, 0.0f);
            buffer.applyGain (channel, onset + length, buffer.getNumSamples() - onset - length, 0.0f);
        }

        return buffer;
    }

    // An exponentially decaying tone: the whole body is a "decay", which is
    // what the sustain control acts on.
    juce::AudioBuffer<float> makeDecay (double seconds = 0.6, double tau = 0.08)
    {
        auto buffer = makeSine (220.0, seconds);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] *= (float) std::exp (-(double) i / (tau * sampleRate));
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    float peakAbs (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }
}

int main()
{
    //==========================================================================
    // Zero attack and zero sustain are mathematically transparent, and the
    // unity gain has to be exact rather than merely close.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto buffer = makeBurst();
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 dB attack and sustain pass the signal through unchanged");
    }

    //==========================================================================
    // A sustained tone has no transient, so neither control may move its level
    // even at the extremes of the range.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 12.0f);
        setParameterValue (processor, ParamIDs::sustain, -12.0f);
        setParameterValue (processor, ParamIDs::detect, 40.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto changeDb = rmsDb (buffer, 0, start, length) - rmsDb (reference, 0, start, length);

        check (std::abs (changeDb) < 0.5, "a sustained tone is not treated as a transient");
    }

    //==========================================================================
    // The attack control has to move the level of a hit in both directions.
    {
        MyFirstTransientShaperAudioProcessor boosted;
        MyFirstTransientShaperAudioProcessor cut;
        MyFirstTransientShaperAudioProcessor neutral;

        for (auto* processor : { &boosted, &cut, &neutral })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::sustain, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (boosted, ParamIDs::attack, 18.0f);
        setParameterValue (cut, ParamIDs::attack, -18.0f);
        setParameterValue (neutral, ParamIDs::attack, 0.0f);

        auto boostedBuffer = makeBurst();
        auto cutBuffer = boostedBuffer;
        auto neutralBuffer = boostedBuffer;

        processAll (boosted, boostedBuffer);
        processAll (cut, cutBuffer);
        processAll (neutral, neutralBuffer);

        const auto onset = (int) (sampleRate * 0.1);
        const auto window = (int) (sampleRate * 0.01);

        const auto referencePeak = peakAbs (neutralBuffer, 0, onset, window);
        const auto boostedPeak   = peakAbs (boostedBuffer, 0, onset, window);
        const auto cutPeak       = peakAbs (cutBuffer, 0, onset, window);

        check (boostedPeak > referencePeak * 1.3f, "+18 dB attack raises the first 10 ms of a hit");
        check (cutPeak < referencePeak * 0.8f, "-18 dB attack lowers the first 10 ms of a hit");
    }

    //==========================================================================
    // The detect time decides how much of the sound counts as body: a long
    // window leaves the attack exposed, a window shorter than the fast
    // follower does the opposite and removes the boost.
    {
        MyFirstTransientShaperAudioProcessor slow;
        MyFirstTransientShaperAudioProcessor fast;

        prepare (slow);
        prepare (fast);

        for (auto* processor : { &slow, &fast })
        {
            setParameterValue (*processor, ParamIDs::attack, 18.0f);
            setParameterValue (*processor, ParamIDs::sustain, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (slow, ParamIDs::detect, 200.0f);
        setParameterValue (fast, ParamIDs::detect, 5.0f);

        auto slowBuffer = makeBurst();
        auto fastBuffer = slowBuffer;

        processAll (slow, slowBuffer);
        processAll (fast, fastBuffer);

        const auto onset = (int) (sampleRate * 0.1);
        const auto window = (int) (sampleRate * 0.03);

        const auto slowRms = rmsDb (slowBuffer, 0, onset, window);
        const auto fastRms = rmsDb (fastBuffer, 0, onset, window);

        check (slowRms > fastRms + 1.0, "a longer detect window exposes more of the attack");
    }

    //==========================================================================
    // Sustain acts on the decay, not on the hit.
    {
        MyFirstTransientShaperAudioProcessor boosted;
        MyFirstTransientShaperAudioProcessor neutral;

        for (auto* processor : { &boosted, &neutral })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::attack, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (boosted, ParamIDs::sustain, 12.0f);
        setParameterValue (neutral, ParamIDs::sustain, 0.0f);

        auto boostedBuffer = makeDecay();
        auto neutralBuffer = boostedBuffer;

        processAll (boosted, boostedBuffer);
        processAll (neutral, neutralBuffer);

        const auto start = (int) (sampleRate * 0.3);
        const auto length = boostedBuffer.getNumSamples() - start;

        const auto changeDb = rmsDb (boostedBuffer, 0, start, length)
                              - rmsDb (neutralBuffer, 0, start, length);

        check (changeDb > 1.0, "+12 dB sustain lifts the decaying body");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the shaper is working.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 24.0f);
        setParameterValue (processor, ParamIDs::sustain, -24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeBurst();
        processAll (processor, warmup);

        auto buffer = makeBurst();
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstTransientShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::attack, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeBurst();
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto warmup = makeBurst();
        processAll (processor, warmup);

        auto buffer = makeBurst();
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Stereo linking: one gain applies to both channels, so a hit on one side
    // must shape the other side by exactly the same amount.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 18.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeBurst();
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto onset = (int) (sampleRate * 0.1);
        const auto window = (int) (sampleRate * 0.02);

        const auto leftGainDb  = rmsDb (buffer, 0, onset, window) - rmsDb (reference, 0, onset, window);
        const auto rightGainDb = rmsDb (buffer, 1, onset, window) - rmsDb (reference, 1, onset, window);

        check (std::abs (leftGainDb - rightGainDb) < 0.01,
               "both channels receive the same shaping gain");
    }

    //==========================================================================
    // The shaping meter holds the peak until it is read, then resets.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 18.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeBurst();
        processAll (processor, buffer);

        const auto peak = processor.getShapingGainDb();

        check (peak > 1.0f, "the meter reports the shaping gain");
        check (std::abs (processor.getShapingGainDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Output trim is applied after shaping, so 6 dB must double the signal.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 0.0f);
        setParameterValue (processor, ParamIDs::sustain, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = rmsDb (buffer, 0, 0, buffer.getNumSamples())
                            - rmsDb (reference, 0, 0, reference.getNumSamples());

        check (std::abs (gainDb - 6.0) < 0.1, "6 dB of output gain doubles the level");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstTransientShaperAudioProcessor processor;

        const auto checkTextRoundTrip = [&processor] (const char* id,
                                                      std::initializer_list<float> values)
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        };

        checkTextRoundTrip (ParamIDs::detect, { 5.0f, 40.0f, 99.96f, 199.94f, 200.0f });
        checkTextRoundTrip (ParamIDs::attack, { -24.0f, -7.5f, 0.0f, 6.0f, 23.94f, 24.0f });
        checkTextRoundTrip (ParamIDs::sustain, { -24.0f, -7.5f, 0.0f, 6.0f, 23.94f, 24.0f });
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstTransientShaperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::attack, 7.5f);
        setParameterValue (processor, ParamIDs::sustain, -4.5f);
        setParameterValue (processor, ParamIDs::detect, 90.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTransientShaperAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* attack = restored.getValueTreeState().getParameter (ParamIDs::attack);
        auto* sustain = restored.getValueTreeState().getParameter (ParamIDs::sustain);
        auto* detect = restored.getValueTreeState().getParameter (ParamIDs::detect);

        check (std::abs (attack->convertFrom0to1 (attack->getValue()) - 7.5f) < 0.1f,
               "the attack survives a state round-trip");
        check (std::abs (sustain->convertFrom0to1 (sustain->getValue()) + 4.5f) < 0.1f,
               "the sustain survives a state round-trip");
        check (std::abs (detect->convertFrom0to1 (detect->getValue()) - 90.0f) < 0.5f,
               "the detect time survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstTransientShaperAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstTransientShaperAudioProcessorEditor> editor (
            static_cast<MyFirstTransientShaperAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            auto* attackSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("attackSlider"));
            auto* sustainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sustainSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (attackSlider != nullptr && sustainSlider != nullptr && mixSlider != nullptr,
                   "the attack, sustain and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (attackSlider != nullptr && sustainSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::attack, 9.5f);
                setParameterValue (editorProcessor, ParamIDs::sustain, -6.5f);

                check (std::abs (attackSlider->getValue() - 9.5) < 0.01,
                       "the attack parameter reaches its knob");
                check (std::abs (sustainSlider->getValue() + 6.5) < 0.01,
                       "the sustain parameter reaches its knob");

                check (! attackSlider->getBounds().intersects (sustainSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
