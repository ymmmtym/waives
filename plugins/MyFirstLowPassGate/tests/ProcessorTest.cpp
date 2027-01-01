// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Mode indices, in the order the choice parameter lists them.
    constexpr float modeBoth = 0.0f;
    constexpr float modeVca = 1.0f;
    constexpr float modeFilter = 2.0f;

    void setParameterValue (MyFirstLowPassGateAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLowPassGateAudioProcessor& processor,
                  int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstLowPassGateAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    /** A sine whose level steps down after `loudSeconds`, the shape the gate is
        meant to react to. */
    juce::AudioBuffer<float> makeLevelStep (double frequency, double seconds,
                                            double loudSeconds,
                                            float loudAmplitude, float quietAmplitude)
    {
        auto buffer = makeSine (frequency, seconds, loudAmplitude);

        const auto step = (int) (sampleRate * loudSeconds);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = step; i < buffer.getNumSamples(); ++i)
                samples[i] = quietAmplitude * std::sin ((float) (2.0 * juce::MathConstants<double>::pi
                                                                  * frequency
                                                                  * (double) i / sampleRate));
        }

        return buffer;
    }

    float rms (const juce::AudioBuffer<float>& buffer, int startSample, int length)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = startSample; i < startSample + length; ++i)
            {
                sum += (double) samples[i] * (double) samples[i];
                ++count;
            }
        }

        return count > 0 ? (float) std::sqrt (sum / (double) count) : 0.0f;
    }

    float maxDifference (const juce::AudioBuffer<float>& a,
                         const juce::AudioBuffer<float>& b,
                         int startSample)
    {
        float worst = 0.0f;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = startSample; i < a.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (channel, i)
                                                     - b.getSample (channel, i)));

        return worst;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    float gainDifferenceDb (float numerator, float denominator)
    {
        return juce::Decibels::gainToDecibels (numerator / juce::jmax (1.0e-9f, denominator));
    }
}

int main()
{
    //==========================================================================
    // Silence stays silent, and the default settings produce no NaN.
    {
        MyFirstLowPassGateAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize * 4);
        buffer.clear();

        processAll (processor, buffer);

        check (peakMagnitude (buffer) <= 1.0e-9f, "silence in, silence out");
        check (processor.getEnvelope() < 1.0e-6f, "silence leaves the opto voltage at zero");
    }

    //==========================================================================
    // Mix 0 % and a settled bypass both return the input untouched, whatever
    // Output says.
    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::resonance, 80.0f);
        prepare (processor);

        auto input = makeSine (440.0, 0.5, 0.3f);
        auto processed = input;
        processAll (processor, processed);

        check (buffersMatch (input, processed, 1.0e-6f),
               "mix 0 % is bit-exact dry even with Output and Resonance engaged");
    }

    {
        MyFirstLowPassGateAudioProcessor processor;
        prepare (processor);

        auto input = makeSine (440.0, 0.5, 0.3f);
        auto processed = input;
        processAll (processor, processed, /* hostBypass = */ true);

        // The wet mix ramps to zero over 20 ms, so compare what follows it.
        const auto settled = (int) (sampleRate * 0.1);

        check (maxDifference (input, processed, settled) < 1.0e-6f,
               "processBlockBypassed() hands the input back unchanged");
    }

    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto input = makeSine (440.0, 0.5, 0.3f);
        auto processed = input;
        processAll (processor, processed);

        check (buffersMatch (input, processed, 1.0e-6f),
               "a session saved bypassed starts dry and stays dry");
    }

    //==========================================================================
    // Decay is the opto's memory: after the level drops, a long decay keeps the
    // gate open far longer than a short one.
    {
        auto measureTail = [] (float decayMs)
        {
            MyFirstLowPassGateAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mode, modeVca);
            setParameterValue (processor, ParamIDs::decay, decayMs);
            setParameterValue (processor, ParamIDs::attack, 2.0f);
            prepare (processor);

            auto buffer = makeLevelStep (500.0, 0.5, 0.2, 0.5f, 0.005f);
            processAll (processor, buffer);

            // Start well after the step, so the window measures how long the
            // gate stays open instead of how loud the note was before it.
            const auto from = (int) (sampleRate * 0.26);
            return rms (buffer, from, (int) (sampleRate * 0.04));
        };

        const auto fast = measureTail (20.0f);
        const auto slow = measureTail (500.0f);

        check (slow > fast * 10.0f,
               "a long decay holds the gate open after the input drops");
    }

    //==========================================================================
    // The same envelope opens the corner, so a loud hit is brighter than a
    // quiet one (Filter mode: level is not touched, only the corner).
    {
        auto brightness = [] (float amplitude)
        {
            MyFirstLowPassGateAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mode, modeFilter);
            setParameterValue (processor, ParamIDs::cutoff, 500.0f);
            setParameterValue (processor, ParamIDs::depth, 100.0f);
            setParameterValue (processor, ParamIDs::resonance, 0.0f);
            setParameterValue (processor, ParamIDs::sensitivity, 0.0f);
            prepare (processor);

            auto buffer = makeSine (5000.0, 0.4, amplitude);
            processAll (processor, buffer);

            return rms (buffer, (int) (sampleRate * 0.3), (int) (sampleRate * 0.1));
        };

        const auto loud = brightness (0.5f);
        const auto quiet = brightness (0.004f);

        check (loud > quiet * 5.0f,
               "a loud hit opens the corner and lets the high band through");
    }

    //==========================================================================
    // Both mode couples level and corner, so the gate is more than a VCA: the
    // quiet passage loses far more than its own level difference.
    {
        auto transfer = [] (float amplitude)
        {
            MyFirstLowPassGateAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mode, modeBoth);
            setParameterValue (processor, ParamIDs::cutoff, 500.0f);
            setParameterValue (processor, ParamIDs::depth, 100.0f);
            setParameterValue (processor, ParamIDs::resonance, 0.0f);
            setParameterValue (processor, ParamIDs::sensitivity, 0.0f);
            prepare (processor);

            auto buffer = makeSine (500.0, 0.5, amplitude);
            processAll (processor, buffer);

            return rms (buffer, (int) (sampleRate * 0.35), (int) (sampleRate * 0.1));
        };

        const auto loud = transfer (0.5f);
        const auto quiet = transfer (0.05f);

        check (gainDifferenceDb (loud, 0.5f) - gainDifferenceDb (quiet, 0.05f) > 20.0f,
               "the quiet passage is gated by more than its own level change");
    }

    //==========================================================================
    // VCA mode only changes the level, so the waveform shape survives.
    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mode, modeVca);
        setParameterValue (processor, ParamIDs::sensitivity, 0.0f);
        prepare (processor);

        auto input = makeSine (500.0, 0.5, 0.5f);
        auto processed = input;
        processAll (processor, processed);

        const auto start = (int) (sampleRate * 0.3);
        const auto length = (int) (sampleRate * 0.1);

        double sum = 0.0;
        int count = 0;

        for (int i = start; i < start + length; ++i)
        {
            const auto dry = input.getSample (0, i);

            if (std::abs (dry) > 0.05f)
            {
                sum += (double) processed.getSample (0, i) / (double) dry;
                ++count;
            }
        }

        const auto gain = (float) (sum / (double) juce::jmax (1, count));

        float worst = 0.0f;

        for (int i = start; i < start + length; ++i)
        {
            const auto dry = input.getSample (0, i);

            if (std::abs (dry) > 0.05f)
                worst = juce::jmax (worst, std::abs (processed.getSample (0, i) / dry - gain));
        }

        check (gain > 0.0f && worst < 0.02f * gain,
               "VCA mode applies one steady gain, not a filter");
    }

    //==========================================================================
    // With the corner wide open and no depth, the filter is transparent.
    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mode, modeFilter);
        setParameterValue (processor, ParamIDs::cutoff, 8000.0f);
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::resonance, 0.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 0.0f);
        prepare (processor);

        auto input = makeSine (500.0, 0.5, 0.3f);
        auto processed = input;
        processAll (processor, processed);

        const auto start = (int) (sampleRate * 0.2);
        const auto length = (int) (sampleRate * 0.2);
        const auto difference = gainDifferenceDb (rms (processed, start, length),
                                                 rms (input, start, length));

        check (std::abs (difference) < 0.5f,
               "an open corner at 0 % depth leaves the level alone");
    }

    //==========================================================================
    // One linked envelope: identical channels stay identical.
    {
        MyFirstLowPassGateAudioProcessor processor;
        prepare (processor);

        auto buffer = makeLevelStep (300.0, 0.5, 0.2, 0.5f, 0.01f);
        processAll (processor, buffer);

        float worst = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (buffer.getSample (0, i)
                                                 - buffer.getSample (1, i)));

        check (worst < 1.0e-6f, "the linked detector keeps an identical pair identical");
    }

    //==========================================================================
    // The envelope meter follows the input and forgets it again.
    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::decay, 100.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 12.0f);
        prepare (processor);

        auto loud = makeSine (500.0, 0.2, 0.5f);
        processAll (processor, loud);

        const auto engaged = processor.getEnvelope();

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 1.0));
        silence.clear();
        processAll (processor, silence);

        check (engaged > 0.5f, "a loud input charges the meter");
        check (processor.getEnvelope() < 0.05f, "a second of silence discharges the meter");
    }

    //==========================================================================
    // Mono buses are accepted and processed.
    {
        MyFirstLowPassGateAudioProcessor processor;
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.3));
        fillWithSine (buffer, 500.0, sampleRate);
        buffer.applyGain (0.5f);

        processAll (processor, buffer);

        check (isFinite (buffer) && peakMagnitude (buffer) > 0.0f,
               "a mono bus passes audio without blowing up");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(),
                               juce::AudioChannelSet::mono())) == false,
               "mismatched input and output layouts are rejected");
    }

    //==========================================================================
    // The worst-case settings stay finite and bounded.
    {
        MyFirstLowPassGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 20.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::decay, 3000.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 24.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> square (2, (int) (sampleRate * 1.0));

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 12) % 2 == 0 ? 0.9f : -0.9f;
        }

        processAll (processor, square);

        check (isFinite (square), "self-oscillating resonance and full depth stay finite");
        check (peakMagnitude (square) < 20.0f, "self-oscillating resonance stays bounded");
    }

    //==========================================================================
    // Session state round-trips.
    {
        MyFirstLowPassGateAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::cutoff, 1200.0f);
        setParameterValue (processor, ParamIDs::depth, 35.0f);
        setParameterValue (processor, ParamIDs::mode, modeFilter);
        setParameterValue (processor, ParamIDs::mix, 60.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstLowPassGateAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto valueOf = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::cutoff) - 1200.0f) < 1.0f
                   && std::abs (valueOf (ParamIDs::depth) - 35.0f) < 0.1f
                   && std::abs (valueOf (ParamIDs::mode) - modeFilter) < 0.01f
                   && std::abs (valueOf (ParamIDs::mix) - 60.0f) < 0.1f,
               "session state round-trips through get/setStateInformation");
    }

    //==========================================================================
    // Every parameter prints a stable string, and the unit-aware ones parse
    // their own text back.
    {
        MyFirstLowPassGateAudioProcessor processor;

        struct Sample { const char* id; float value; };

        const Sample samples[] = {
            { ParamIDs::cutoff, 250.0f },
            { ParamIDs::cutoff, 4000.0f },
            { ParamIDs::attack, 2.0f },
            { ParamIDs::decay, 350.0f },
            { ParamIDs::decay, 2500.0f },
            { ParamIDs::sensitivity, -6.0f },
            { ParamIDs::resonance, 25.0f },
            { ParamIDs::mix, 100.0f },
            { ParamIDs::output, 3.0f },
        };

        for (const auto& sample : samples)
        {
            auto* parameter = processor.getValueTreeState().getParameter (sample.id);
            const auto normalised = parameter->convertTo0to1 (sample.value);

            const auto first = parameter->getText (normalised, 8);
            const auto second = parameter->getText (normalised, 8);

            const auto message = juce::String (sample.id) + " text settles: "
                                 + first + " -> " + second;

            check (first == second && first.isNotEmpty(), message.toRawUTF8());
        }

        // The unit-aware parameters have to read their own text back, or the
        // host's text entry and the GUI's display disagree.
        const Sample parseable[] = {
            { ParamIDs::cutoff, 250.0f },
            { ParamIDs::cutoff, 4000.0f },
            { ParamIDs::attack, 2.0f },
            { ParamIDs::decay, 350.0f },
            { ParamIDs::decay, 2500.0f },
        };

        for (const auto& sample : parseable)
        {
            auto* parameter = processor.getValueTreeState().getParameter (sample.id);
            const auto text = parameter->getText (parameter->convertTo0to1 (sample.value), 8);

            // getValueForText() speaks normalised values, so convert back.
            const auto parsed = parameter->convertFrom0to1 (parameter->getValueForText (text));
            const auto tolerance = juce::jmax (0.05f, std::abs (sample.value) * 0.001f);

            check (std::abs (parsed - sample.value) <= tolerance,
                   (juce::String (sample.id) + " text round-trips: " + text).toRawUTF8());
        }
    }

    //==========================================================================
    // Editor smoke test: the controls exist, are bound, and the smallest
    // allowed size is respected.
    {
        MyFirstLowPassGateAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstLowPassGateAudioProcessorEditor> editor (
            static_cast<MyFirstLowPassGateAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (720, 420);

            auto* cutoffSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("cutoffSlider"));
            auto* decaySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("decaySlider"));
            auto* modeBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("modeBox"));

            check (cutoffSlider != nullptr && decaySlider != nullptr && modeBox != nullptr,
                   "the cutoff, decay and mode controls are there");

            if (cutoffSlider != nullptr && decaySlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::cutoff, 900.0f);
                setParameterValue (editorProcessor, ParamIDs::decay, 800.0f);

                check (std::abs (cutoffSlider->getValue() - 900.0) < 1.0
                           && std::abs (decaySlider->getValue() - 800.0) < 1.0,
                       "parameters reach their knobs");
            }

            auto* constrainer = editor->getConstrainer();

            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 380,
                   "620x380 is the smallest size the layout allows");
        }
    }

    return report();
}
