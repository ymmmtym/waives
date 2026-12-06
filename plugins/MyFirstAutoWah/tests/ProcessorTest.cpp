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

    void setParameterValue (MyFirstAutoWahAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoWahAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoWahAudioProcessor& processor,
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

    bool tailsMatch (const juce::AudioBuffer<float>& a,
                     const juce::AudioBuffer<float>& b,
                     int startSample,
                     float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            for (int i = startSample; i < a.getNumSamples(); ++i)
            {
                const auto left = a.getSample (channel, i);
                const auto right = b.getSample (channel, i);

                if (! std::isfinite (left) || ! std::isfinite (right))
                    return false;

                if (std::abs (left - right) > tolerance)
                    return false;
            }
        }

        return true;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int start)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            for (int i = start; i < buffer.getNumSamples(); ++i)
            {
                const auto value = (double) buffer.getSample (channel, i);
                sum += value * value;
                ++count;
            }
        }

        return count > 0 ? std::sqrt (sum / (double) count) : 0.0;
    }
}

int main()
{
    //==========================================================================
    // Mix 0 must be an exact pass-through, even with a non-zero output trim.
    {
        MyFirstAutoWahAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 passes the input through unchanged");
    }

    //==========================================================================
    // The bypass parameter is exact from the first sample when the session
    // starts bypassed, and the output trim stays out of the dry path.
    {
        MyFirstAutoWahAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 18.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the input through unchanged");
    }

    //==========================================================================
    // Host bypass crossfades to the dry signal and then stays bit-exact.
    {
        MyFirstAutoWahAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.6);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (tailsMatch (buffer, reference, (int) (0.1 * sampleRate)),
               "the host bypass settles to the unchanged input");
    }

    //==========================================================================
    // A loud signal must sweep the corner higher than a quiet one.
    {
        const auto cutoffFor = [] (float amplitude)
        {
            MyFirstAutoWahAudioProcessor processor;
            setParameterValue (processor, ParamIDs::frequency, 300.0f);
            setParameterValue (processor, ParamIDs::range, 2.5f);
            setParameterValue (processor, ParamIDs::resonance, 4.0f);
            setParameterValue (processor, ParamIDs::sensitivity, 0.0f);
            setParameterValue (processor, ParamIDs::attack, 2.0f);
            setParameterValue (processor, ParamIDs::release, 180.0f);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::output, 0.0f);

            prepare (processor);

            auto buffer = makeSine (220.0, 0.25, amplitude);
            processAll (processor, buffer);

            return processor.getCurrentCutoffHz();
        };

        const auto loud = cutoffFor (0.8f);
        const auto quiet = cutoffFor (0.001f);

        check (loud > quiet * 1.5f,
               "a loud input sweeps the band-pass above a quiet one");
        check (quiet < 400.0f, "a quiet input stays near the resting frequency");
    }

    //==========================================================================
    // Sensitivity scales the detector, so a quiet source can reach the same
    // sweep as a loud one.
    {
        const auto cutoffFor = [] (float sensitivity)
        {
            MyFirstAutoWahAudioProcessor processor;
            setParameterValue (processor, ParamIDs::frequency, 300.0f);
            setParameterValue (processor, ParamIDs::range, 2.5f);
            setParameterValue (processor, ParamIDs::sensitivity, sensitivity);
            setParameterValue (processor, ParamIDs::mix, 100.0f);

            prepare (processor);

            auto buffer = makeSine (220.0, 0.25, 0.05f);
            processAll (processor, buffer);

            return processor.getCurrentCutoffHz();
        };

        const auto plain = cutoffFor (0.0f);
        const auto boosted = cutoffFor (24.0f);

        check (boosted > plain * 1.5f,
               "sensitivity raises the sweep for a quiet input");
    }

    //==========================================================================
    // At full wet the effect must change the signal but stay finite and audible.
    {
        MyFirstAutoWahAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 300.0f);
        setParameterValue (processor, ParamIDs::range, 2.5f);
        setParameterValue (processor, ParamIDs::resonance, 6.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.3f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (! buffersMatch (buffer, reference, 1.0e-4f),
               "the wah changes the signal at full wet");
        check (rms (buffer, buffer.getNumSamples() / 2) > 1.0e-4,
               "the wet output is finite and not silent");
    }

    //==========================================================================
    // Mono is supported and does not produce NaNs.
    {
        MyFirstAutoWahAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.25));
        fillWithSine (buffer, 440.0, sampleRate);

        processAll (processor, buffer);

        check (rms (buffer, 0) > 0.0 && rms (buffer, 0) < 4.0,
               "mono processing stays finite");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstAutoWahAudioProcessor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::range, ParamIDs::resonance,
                                ParamIDs::sensitivity, ParamIDs::attack, ParamIDs::release,
                                ParamIDs::mix, ParamIDs::output })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f })
            {
                const auto first = parameter->getText (value, 32);
                const auto back = parameter->getValueForText (first);
                const auto second = parameter->getText (back, 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstAutoWahAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 1200.0f);
        setParameterValue (processor, ParamIDs::mix, 42.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstAutoWahAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::frequency);
        auto* mix = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 1200.0f) < 0.5f,
               "the frequency survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 42.0f) < 0.05f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstAutoWahAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstAutoWahAudioProcessorEditor> editor (
            static_cast<MyFirstAutoWahAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (760, 440);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (frequencySlider != nullptr && mixSlider != nullptr,
                   "the frequency and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 760
                       && constrainer->getMinimumHeight() == 440,
                   "760x440 is the smallest size the layout allows");

            if (frequencySlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 880.0f);
                setParameterValue (editorProcessor, ParamIDs::mix, 37.5f);

                check (std::abs (frequencySlider->getValue() - 880.0) < 0.5,
                       "the frequency parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 37.5) < 0.01,
                       "the mix parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
