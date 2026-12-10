// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <array>
#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstDoublerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDoublerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDoublerAudioProcessor& processor,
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
        buffer.applyGain (amplitude);

        return buffer;
    }

    juce::AudioBuffer<float> makeImpulse (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    int firstNonZeroSample (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto* samples = buffer.getReadPointer (channel);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (samples[i]) > 1.0e-6f)
                return i;

        return -1;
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

    void disableModulation (MyFirstDoublerAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::drift, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 20000.0f);
    }

    void setAllParameters (MyFirstDoublerAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::time, 10.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        setParameterValue (processor, ParamIDs::rate, 1.0f);
        disableModulation (processor);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % has to be a true identity, not merely close.
    {
        MyFirstDoublerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // The bypass parameter returns the dry take without touching the delay line.
    {
        MyFirstDoublerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    //==========================================================================
    // The host bypass is a separate code path and must crossfade back to dry.
    {
        MyFirstDoublerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.3);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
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
    // The tap sits exactly TIME behind the input.
    {
        MyFirstDoublerAudioProcessor processor;
        setAllParameters (processor);
        prepare (processor);

        auto buffer = makeImpulse (0.1);
        processAll (processor, buffer);

        const auto expected = (int) std::lround (0.010 * sampleRate);
        const auto onset = firstNonZeroSample (buffer, 0);

        check (std::abs (onset - expected) <= 1,
               "the left tap lands at the TIME setting");
    }

    //==========================================================================
    // SPREAD delays the right tap by the extra amount, which is what creates
    // width even from a mono source.
    {
        MyFirstDoublerAudioProcessor processor;
        setAllParameters (processor);
        setParameterValue (processor, ParamIDs::spread, 10.0f);
        prepare (processor);

        auto buffer = makeImpulse (0.1);
        processAll (processor, buffer);

        const auto leftOnset  = firstNonZeroSample (buffer, 0);
        const auto rightOnset = firstNonZeroSample (buffer, 1);
        const auto expectedOffset = (int) std::lround (0.010 * sampleRate);

        check (std::abs (leftOnset - (int) std::lround (0.010 * sampleRate)) <= 1,
               "the left tap ignores SPREAD");
        check (std::abs ((rightOnset - leftOnset) - expectedOffset) <= 2,
               "SPREAD offsets the right tap by exactly the extra delay");
    }

    //==========================================================================
    // At full mix the dry take is gone: the output starts only when the tap
    // arrives.
    {
        MyFirstDoublerAudioProcessor processor;
        setAllParameters (processor);
        prepare (processor);

        auto buffer = makeImpulse (0.1);
        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, 0)) < 1.0e-6f,
               "mix 100 % removes the dry take");
        check (firstNonZeroSample (buffer, 0) > 400,
               "mix 100 % leaves only the delayed double");
    }

    //==========================================================================
    // DRIFT has to move the read position; with it off the output is static.
    {
        MyFirstDoublerAudioProcessor still;
        MyFirstDoublerAudioProcessor drifting;

        for (auto* processor : { &still, &drifting })
        {
            setAllParameters (*processor);
            setParameterValue (*processor, ParamIDs::rate, 1.0f);
            prepare (*processor);
        }

        setParameterValue (drifting, ParamIDs::drift, 100.0f);

        auto stillBuffer = makeSine (800.0, 1.0, 0.5f);
        auto driftBuffer = stillBuffer;

        processAll (still, stillBuffer);
        processAll (drifting, driftBuffer);

        const auto start = (int) (sampleRate * 0.1);
        double difference = 0.0;

        for (int i = start; i < stillBuffer.getNumSamples(); ++i)
        {
            const auto delta = (double) stillBuffer.getSample (0, i)
                               - (double) driftBuffer.getSample (0, i);
            difference += delta * delta;
        }

        const auto differenceRms = std::sqrt (difference
                                              / (double) (stillBuffer.getNumSamples() - start));

        check (differenceRms > 1.0e-3, "DRIFT modulates the delay and changes the signal");
    }

    //==========================================================================
    // TONE darkens the double: a low setting must remove the highs.
    {
        MyFirstDoublerAudioProcessor bright;
        MyFirstDoublerAudioProcessor dark;

        for (auto* processor : { &bright, &dark })
        {
            setAllParameters (*processor);
            prepare (*processor);
        }

        setParameterValue (dark, ParamIDs::tone, 500.0f);

        auto brightBuffer = makeSine (8000.0, 1.0, 0.5f);
        auto darkBuffer = brightBuffer;

        processAll (bright, brightBuffer);
        processAll (dark, darkBuffer);

        const auto attenuation = tailRmsDb (brightBuffer, 0) - tailRmsDb (darkBuffer, 0);

        check (attenuation > 15.0, "TONE attenuates the highs of the double");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDoublerAudioProcessor processor;

        for (const auto* id : { ParamIDs::mix, ParamIDs::time, ParamIDs::spread,
                                ParamIDs::drift, ParamIDs::rate, ParamIDs::tone })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            const auto first = parameter->getText (parameter->convertTo0to1 (3.7f), 32);
            const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
            const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

            const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDoublerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 62.5f);
        setParameterValue (processor, ParamIDs::time, 26.5f);
        setParameterValue (processor, ParamIDs::spread, 13.5f);
        setParameterValue (processor, ParamIDs::drift, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDoublerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto valueOf = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::mix) - 62.5f) < 0.1f,
               "the mix survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::time) - 26.5f) < 0.1f,
               "the time survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::spread) - 13.5f) < 0.1f,
               "the spread survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::drift) - 70.0f) < 0.1f,
               "the drift survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstDoublerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDoublerAudioProcessorEditor> editor (
            static_cast<MyFirstDoublerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 400);

            const char* names[] = { "mixSlider", "timeSlider", "spreadSlider",
                                    "driftSlider", "rateSlider", "toneSlider" };

            bool allPresent = true;
            std::array<juce::Slider*, 6> sliders {};

            for (size_t i = 0; i < sliders.size(); ++i)
            {
                sliders[i] = dynamic_cast<juce::Slider*> (editor->findChildWithID (names[i]));
                allPresent = allPresent && sliders[i] != nullptr;
            }

            check (allPresent, "all six knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 400,
                   "640x400 is the smallest size the layout allows");

            if (allPresent)
            {
                setParameterValue (editorProcessor, ParamIDs::mix, 42.0f);
                setParameterValue (editorProcessor, ParamIDs::time, 12.5f);

                check (std::abs (sliders[0]->getValue() - 42.0f) < 0.01f,
                       "the mix parameter reaches its knob");
                check (std::abs (sliders[1]->getValue() - 12.5f) < 0.01f,
                       "the time parameter reaches its knob");

                bool overlap = false;

                for (size_t a = 0; a < sliders.size(); ++a)
                    for (size_t b = a + 1; b < sliders.size(); ++b)
                        overlap = overlap
                                  || sliders[a]->getBounds().intersects (sliders[b]->getBounds());

                check (! overlap, "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
