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

    void setParameterValue (MyFirstMonoMakerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMonoMakerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMonoMakerAudioProcessor& processor,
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

    // Same tone in both channels, so the side signal is empty.
    juce::AudioBuffer<float> makeMonoSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // Tone on the left only: mid and side both carry half the tone.
    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.clear (1, 0, buffer.getNumSamples());
        return buffer;
    }

    juce::AudioBuffer<float> makeOutOfPhaseSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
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

    double sideRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto side = 0.5 * ((double) buffer.getSample (0, start + i)
                                     - (double) buffer.getSample (1, start + i));
            sum += side * side;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    double midRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto mid = 0.5 * ((double) buffer.getSample (0, start + i)
                                    + (double) buffer.getSample (1, start + i));
            sum += mid * mid;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    // The last 0.3 s of a 0.6 s buffer: past the crossover's start-up transient.
    int steadyStart (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() / 2;
    }

    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    double sideReductionDb (const juce::AudioBuffer<float>& reference,
                            const juce::AudioBuffer<float>& processed)
    {
        return sideRmsDb (reference, steadyStart (reference), steadyLength (reference))
               - sideRmsDb (processed, steadyStart (processed), steadyLength (processed));
    }

    void setSlopeAndMonitor (MyFirstMonoMakerAudioProcessor& processor,
                             int slopeIndex, int monitorIndex)
    {
        setParameterValue (processor, ParamIDs::slope, (float) slopeIndex);
        setParameterValue (processor, ParamIDs::monitor, (float) monitorIndex);
    }
}

int main()
{
    //==========================================================================
    // Amount 0 must be a bit-transparent passthrough at every slope.
    {
        for (int slope = 0; slope < 2; ++slope)
        {
            MyFirstMonoMakerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::amount, 0.0f);
            setSlopeAndMonitor (processor, slope, 0);

            prepare (processor);

            auto buffer = makeLeftOnlySine (60.0, 0.5);
            const auto reference = buffer;

            processAll (processor, buffer);

            check (buffersMatch (buffer, reference),
                   slope == 0 ? "amount 0 is transparent at 24 dB/oct"
                              : "amount 0 is transparent at 48 dB/oct");
        }
    }

    //==========================================================================
    // With a mono input there is no side signal to collapse, so the output has
    // to keep the input level: this checks that the two bands sum flat.
    {
        for (int slope = 0; slope < 2; ++slope)
        {
            for (const auto frequency : { 30.0, 120.0, 1000.0, 6000.0 })
            {
                MyFirstMonoMakerAudioProcessor processor;
                setParameterValue (processor, ParamIDs::frequency, 120.0f);
                setParameterValue (processor, ParamIDs::amount, 100.0f);
                setSlopeAndMonitor (processor, slope, 0);

                prepare (processor);

                auto buffer = makeMonoSine (frequency, 0.6);
                const auto reference = buffer;

                processAll (processor, buffer);

                const auto start = steadyStart (buffer);
                const auto length = steadyLength (buffer);
                const auto delta = rmsDb (buffer, 0, start, length)
                                   - rmsDb (reference, 0, start, length);

                const auto message = juce::String ("the crossover sums flat at ")
                                         + juce::String (frequency, 0) + " Hz ("
                                         + (slope == 0 ? "24" : "48") + " dB/oct): "
                                         + juce::String (delta, 2) + " dB";

                check (std::abs (delta) < 0.2, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // Low side content below the corner is collapsed to mono.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 200.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setSlopeAndMonitor (processor, 0, 0);

        prepare (processor);

        auto buffer = makeLeftOnlySine (50.0, 0.6);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = steadyLength (buffer);

        check (sideReductionDb (reference, buffer) > 40.0,
               "a 50 Hz side signal is collapsed by more than 40 dB at 24 dB/oct");

        const auto midDelta = midRmsDb (buffer, start, length)
                              - midRmsDb (reference, start, length);

        check (std::abs (midDelta) < 0.5,
               "the mono sum of the low band is kept at its original level");
    }

    //==========================================================================
    // The steeper slope removes more of the low side content.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 200.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setSlopeAndMonitor (processor, 1, 0);

        prepare (processor);

        auto buffer = makeLeftOnlySine (50.0, 0.6);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (sideReductionDb (reference, buffer) > 85.0,
               "48 dB/oct collapses the same low side content by more than 85 dB");
    }

    //==========================================================================
    // Above the corner the stereo image is untouched.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 120.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setSlopeAndMonitor (processor, 0, 0);

        prepare (processor);

        auto buffer = makeOutOfPhaseSine (6000.0, 0.6);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = sideReductionDb (reference, buffer);

        check (std::abs (change) < 0.2,
               "out-of-phase content at 6 kHz keeps its level");
    }

    //==========================================================================
    // Amount controls how much of the low side content is removed.
    {
        const auto reduction = [] (float amount)
        {
            MyFirstMonoMakerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::frequency, 120.0f);
            setParameterValue (processor, ParamIDs::amount, amount);
            setSlopeAndMonitor (processor, 0, 0);

            prepare (processor);

            auto buffer = makeOutOfPhaseSine (50.0, 0.6);
            const auto reference = buffer;

            processAll (processor, buffer);

            return sideReductionDb (reference, buffer);
        };

        const auto none = reduction (0.0f);
        const auto half = reduction (50.0f);
        const auto full = reduction (100.0f);

        check (std::abs (none) < 0.1, "amount 0 leaves the low side content alone");
        check (half > 3.0 && half < 12.0,
               "amount 50 removes part of the low side content");
        check (full > 25.0, "amount 100 removes the low side content");
        check (none < half && half < full, "the collapse grows with amount");
    }

    //==========================================================================
    // The band monitor solos what the collapse is working on.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 120.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);

        prepare (processor);

        const auto level = [&processor] (double frequency, int monitor)
        {
            setSlopeAndMonitor (processor, 0, monitor);

            auto buffer = makeMonoSine (frequency, 0.6);
            const auto reference = buffer;

            processAll (processor, buffer);

            const auto start = steadyStart (buffer);
            const auto length = steadyLength (buffer);
            return rmsDb (buffer, 0, start, length)
                   - rmsDb (reference, 0, start, length);
        };

        check (std::abs (level (50.0, 1)) < 0.5, "the low band monitor passes 50 Hz");
        check (level (6000.0, 1) < -60.0, "the low band monitor rejects 6 kHz");
        check (std::abs (level (6000.0, 2)) < 0.5, "the high band monitor passes 6 kHz");
        check (level (50.0, 2) < -25.0, "the high band monitor rejects 50 Hz");
        check (std::abs (level (50.0, 0)) < 0.2,
               "the full monitor keeps a mono 50 Hz signal at its level");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeOutOfPhaseSine (50.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the signal through");

        auto hostBuffer = makeOutOfPhaseSine (50.0, 0.5);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // A mono layout has no side signal, so the processor must not touch it.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setSlopeAndMonitor (processor, 0, 0);

        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 80.0, sampleRate);

        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "a mono buffer passes through unchanged");
    }

    //==========================================================================
    // Silence stays silent and extreme settings stay finite.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setSlopeAndMonitor (processor, 1, 0);

        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();

        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");

        // Sweep the corner while the signal plays: retuning must not blow up.
        auto buffer = makeOutOfPhaseSine (100.0, 0.5);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::frequency,
                               block % 2 == 0 ? 20.0f : 500.0f);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(),
                                           block * blockSize, blockSize);
            juce::MidiBuffer midi;
            processor.processBlock (view, midi);

            for (int channel = 0; channel < view.getNumChannels(); ++channel)
                for (int i = 0; i < view.getNumSamples(); ++i)
                {
                    const auto value = view.getSample (channel, i);
                    finite = finite && std::isfinite (value);
                    peak = juce::jmax (peak, std::abs (value));
                }
        }

        check (finite && peak < 2.0f, "rapid retuning stays finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMonoMakerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 95.0f);
        setParameterValue (processor, ParamIDs::amount, 35.0f);
        setSlopeAndMonitor (processor, 1, 2);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMonoMakerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        auto* frequency = apvts.getParameter (ParamIDs::frequency);
        auto* amount = apvts.getParameter (ParamIDs::amount);
        auto* slope = apvts.getParameter (ParamIDs::slope);
        auto* monitor = apvts.getParameter (ParamIDs::monitor);

        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 95.0f) < 0.5f,
               "the frequency survives a state round-trip");
        check (std::abs (amount->convertFrom0to1 (amount->getValue()) - 35.0f) < 0.1f,
               "the amount survives a state round-trip");
        check (std::abs (slope->convertFrom0to1 (slope->getValue()) - 1.0f) < 0.01f,
               "the slope survives a state round-trip");
        check (std::abs (monitor->convertFrom0to1 (monitor->getValue()) - 2.0f) < 0.01f,
               "the monitor survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMonoMakerAudioProcessor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::amount,
                                ParamIDs::slope, ParamIDs::monitor })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const auto first = parameter->getText (value, 32);
                const auto second = parameter->getText (parameter->getValueForText (first), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide at the smallest allowed size.
    {
        MyFirstMonoMakerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMonoMakerAudioProcessorEditor> editor (
            static_cast<MyFirstMonoMakerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (520, 300);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* amountSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("amountSlider"));
            auto* slopeBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("slopeBox"));
            auto* monitorBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("monitorBox"));

            check (frequencySlider != nullptr && amountSlider != nullptr
                       && slopeBox != nullptr && monitorBox != nullptr,
                   "the frequency and amount knobs and both menus are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 520
                       && constrainer->getMinimumHeight() == 300,
                   "520x300 is the smallest size the layout allows");

            if (frequencySlider != nullptr && amountSlider != nullptr
                && slopeBox != nullptr && monitorBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 180.0f);
                setParameterValue (editorProcessor, ParamIDs::amount, 40.0f);
                setParameterValue (editorProcessor, ParamIDs::slope, 1.0f);

                check (std::abs (frequencySlider->getValue() - 180.0) < 0.5,
                       "the frequency parameter reaches its knob");
                check (std::abs (amountSlider->getValue() - 40.0) < 0.1,
                       "the amount parameter reaches its knob");
                check (slopeBox->getSelectedItemIndex() == 1,
                       "the slope parameter reaches its menu");

                check (! frequencySlider->getBounds().intersects (amountSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
                check (! slopeBox->getBounds().intersects (monitorBox->getBounds()),
                       "the menus do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
