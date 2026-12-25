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

    using Processor = MyFirstDispersionAudioProcessor;

    void setParameterValue (Processor& processor, const char* parameterID, float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (Processor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (Processor& processor, juce::AudioBuffer<float>& buffer, bool hostBypass = false)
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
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

    /** The steady-state peak: a tone that starts mid-air rings the filters once,
        which is not a level change. */
    float tailPeak (const juce::AudioBuffer<float>& buffer)
    {
        const auto start = buffer.getNumSamples() / 2;
        auto maximum = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            maximum = juce::jmax (maximum, buffer.getMagnitude (channel, start,
                                                               buffer.getNumSamples() - start));

        return maximum;
    }

    /** RMS of (processed - dry) in dB relative to the dry signal. */
    double differenceDb (const juce::AudioBuffer<float>& processed,
                         const juce::AudioBuffer<float>& dry)
    {
        const auto start = processed.getNumSamples() / 2;
        const auto length = processed.getNumSamples() - start;

        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto delta = (double) processed.getSample (0, start + i)
                                   - (double) dry.getSample (0, start + i);
            sum += delta * delta;
        }

        const auto difference = std::sqrt (sum / (double) length);

        return juce::Decibels::gainToDecibels (difference, -120.0)
                   - rmsDb (dry, 0, start, length);
    }

    void setStageDefaults (Processor& processor)
    {
        setParameterValue (processor, ParamIDs::frequency, 800.0f);
        setParameterValue (processor, ParamIDs::spread, 2.0f);
        setParameterValue (processor, ParamIDs::stages, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }

    juce::AudioBuffer<float> render (Processor& processor, const juce::AudioBuffer<float>& source,
                                     bool hostBypass = false)
    {
        auto buffer = source;
        processAll (processor, buffer, hostBypass);
        return buffer;
    }
}

int main()
{
    //==========================================================================
    // Zero stages is a true bypass: the sample loop adds exactly zero, so the
    // output has to be bit-exact even with the mix at 100 %.
    {
        Processor processor;
        prepare (processor);
        setStageDefaults (processor);
        setParameterValue (processor, ParamIDs::stages, 0.0f);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "0 stages leaves the signal bit-exact at 100 % mix");
    }

    //==========================================================================
    // Mix at 0 % is a true bypass too, with the whole cascade running.
    {
        Processor processor;
        setStageDefaults (processor);
        setParameterValue (processor, ParamIDs::stages, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "0 % mix leaves the signal bit-exact with 12 stages");
    }

    //==========================================================================
    // The point of the plugin: every allpass stage passes all magnitudes, so
    // the level of a steady sine must not move, and nothing may be boosted.
    {
        for (const auto frequency : { 100.0, 200.0, 1000.0, 5000.0, 12000.0 })
        {
            Processor fresh;
            prepare (fresh);
            setStageDefaults (fresh);
            setParameterValue (fresh, ParamIDs::stages, 12.0f);

            auto buffer = makeSine (frequency, 0.5);
            const auto reference = buffer;

            processAll (fresh, buffer);

            const auto delta = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));
            const auto message = juce::String (frequency, 0)
                                     + " Hz keeps its level through the cascade: "
                                     + juce::String (delta, 4) + " dB";

            check (delta < 0.1, message.toRawUTF8());

            const auto message2 = juce::String (frequency, 0) + " Hz is never boosted";
            check (tailPeak (buffer) <= tailPeak (reference) * 1.001f, message2.toRawUTF8());
        }
    }

    //==========================================================================
    // ...and the phase really does move: the dispersed signal has to differ
    // from the dry one by a meaningful amount, not by rounding noise.
    {
        Processor processor;
        prepare (processor);
        setStageDefaults (processor);
        setParameterValue (processor, ParamIDs::stages, 12.0f);

        const auto reference = makeSine (1000.0, 0.5);
        const auto processed = render (processor, reference);

        check (differenceDb (processed, reference) > -20.0,
               "12 stages rotate the phase of a 1 kHz sine enough to be audible");

        // Both channels have their own state but share the coefficients, so a
        // stereo signal has to stay identical in both channels.
        const auto leftRightDelta = std::abs (tailRmsDb (processed, 0) - tailRmsDb (processed, 1));

        check (leftRightDelta < 0.01, "left and right are processed identically");
    }

    //==========================================================================
    // Frequency and stages are audible controls, and they do not collapse to
    // the same sound.
    {
        const auto reference = makeSine (1000.0, 0.5);

        Processor lowCentre;
        prepare (lowCentre);
        setStageDefaults (lowCentre);
        setParameterValue (lowCentre, ParamIDs::stages, 12.0f);
        setParameterValue (lowCentre, ParamIDs::frequency, 150.0f);

        Processor highCentre;
        prepare (highCentre);
        setStageDefaults (highCentre);
        setParameterValue (highCentre, ParamIDs::stages, 12.0f);
        setParameterValue (highCentre, ParamIDs::frequency, 6000.0f);

        const auto low = render (lowCentre, reference);
        const auto high = render (highCentre, reference);

        check (differenceDb (low, high) > -20.0,
               "a low centre and a high centre give different dispersion");

        Processor fewStages;
        prepare (fewStages);
        setStageDefaults (fewStages);
        setParameterValue (fewStages, ParamIDs::frequency, 150.0f);
        setParameterValue (fewStages, ParamIDs::stages, 1.0f);

        const auto few = render (fewStages, reference);

        check (differenceDb (few, low) > -20.0, "1 stage and 12 stages are different");
    }

    //==========================================================================
    // Output trim, measured with the cascade out of the way so the output is a
    // pure gain.
    {
        for (const auto trim : { 6.0f, -12.0f })
        {
            Processor processor;
            prepare (processor);
            setStageDefaults (processor);
            setParameterValue (processor, ParamIDs::stages, 0.0f);
            setParameterValue (processor, ParamIDs::output, trim);

            const auto reference = makeSine (440.0, 0.5);
            const auto processed = render (processor, reference);

            const auto delta = tailRmsDb (processed, 0) - tailRmsDb (reference, 0);
            const auto message = "the output trim hits " + juce::String (trim, 1)
                                     + " dB: " + juce::String (delta, 3) + " dB";

            check (std::abs (delta - trim) < 0.01, message.toRawUTF8());
        }
    }

    //==========================================================================
    // Bypass, both through the parameter and through the host callback: the
    // tail has to be the untouched dry signal.
    {
        const auto reference = makeSine (1000.0, 0.5);

        Processor parameterBypass;
        prepare (parameterBypass);
        setStageDefaults (parameterBypass);
        setParameterValue (parameterBypass, ParamIDs::stages, 12.0f);
        setParameterValue (parameterBypass, ParamIDs::output, 6.0f);
        setParameterValue (parameterBypass, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (1000.0, 0.2);
        processAll (parameterBypass, warmup);

        const auto bypassed = render (parameterBypass, reference);

        check (std::abs (tailRmsDb (bypassed, 0) - tailRmsDb (reference, 0)) < 0.01,
               "the Bypass parameter crossfades back to the dry signal");

        Processor hostBypass;
        prepare (hostBypass);
        setStageDefaults (hostBypass);
        setParameterValue (hostBypass, ParamIDs::stages, 12.0f);

        auto warmup2 = makeSine (1000.0, 0.2);
        processAll (hostBypass, warmup2);

        const auto hostBypassed = render (hostBypass, reference, true);

        check (std::abs (tailRmsDb (hostBypassed, 0) - tailRmsDb (reference, 0)) < 0.01,
               "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Mono works as well as stereo.
    {
        Processor processor;
        prepare (processor, 1);
        setStageDefaults (processor);
        setParameterValue (processor, ParamIDs::stages, 12.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.5f, 1);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0)) < 0.1,
               "a mono buffer keeps its level");
        check (differenceDb (buffer, reference) > -20.0, "a mono buffer is dispersed");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        Processor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::spread, ParamIDs::stages,
                                ParamIDs::mix, ParamIDs::output })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);
            const auto span = parameter->getNormalisableRange();

            for (const auto position : { 0.0f, 0.5f, 1.0f })
            {
                const auto value = span.convertFrom0to1 (position);
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first
                                         + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }

        auto* stages = processor.getValueTreeState().getParameter (ParamIDs::stages);
        check (stages->getText (stages->convertTo0to1 (1.0f), 32) == "1 stage",
               "a single stage is reported in the singular");
        check (stages->getText (stages->convertTo0to1 (12.0f), 32) == "12 stages",
               "the stage count is reported in the plural");
    }

    //==========================================================================
    // State round-trip.
    {
        Processor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 2000.0f);
        setParameterValue (processor, ParamIDs::spread, 3.0f);
        setParameterValue (processor, ParamIDs::stages, 9.0f);
        setParameterValue (processor, ParamIDs::mix, 40.0f);
        setParameterValue (processor, ParamIDs::output, -3.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        Processor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto value = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (value (ParamIDs::frequency) - 2000.0f) < 1.0f,
               "the frequency survives a state round-trip");
        check (std::abs (value (ParamIDs::spread) - 3.0f) < 0.1f,
               "the spread survives a state round-trip");
        check (std::abs (value (ParamIDs::stages) - 9.0f) < 0.5f,
               "the stage count survives a state round-trip");
        check (std::abs (value (ParamIDs::mix) - 40.0f) < 0.2f,
               "the mix survives a state round-trip");
        check (std::abs (value (ParamIDs::output) + 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        Processor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDispersionAudioProcessorEditor> editor (
            static_cast<MyFirstDispersionAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (680, 340);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* spreadSlider    = dynamic_cast<juce::Slider*> (editor->findChildWithID ("spreadSlider"));
            auto* stagesSlider    = dynamic_cast<juce::Slider*> (editor->findChildWithID ("stagesSlider"));
            auto* mixSlider       = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* outputSlider    = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));

            check (frequencySlider != nullptr && spreadSlider != nullptr && stagesSlider != nullptr
                       && mixSlider != nullptr && outputSlider != nullptr,
                   "all five knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 680
                       && constrainer->getMinimumHeight() == 340,
                   "680x340 is the smallest size the layout allows");

            if (frequencySlider != nullptr && stagesSlider != nullptr && outputSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 1500.0f);
                setParameterValue (editorProcessor, ParamIDs::stages, 9.0f);
                setParameterValue (editorProcessor, ParamIDs::output, -4.0f);

                check (std::abs (frequencySlider->getValue() - 1500.0) < 1.0,
                       "the frequency parameter reaches its knob");
                check (std::abs (stagesSlider->getValue() - 9.0) < 0.01,
                       "the stage count parameter reaches its knob");
                check (std::abs (outputSlider->getValue() + 4.0) < 0.01,
                       "the output parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (outputSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
