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

    void setParameterValue (MyFirstMultibandImagerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandImagerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandImagerAudioProcessor& processor,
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

    // Two equal-frequency channels with a phase offset, so the side signal can
    // be pushed into a chosen band.
    juce::AudioBuffer<float> makeSideSignal (double frequency, double phase,
                                             double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            left[i]  = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                     * frequency * i / sampleRate);
            right[i] = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                     * frequency * i / sampleRate + phase);
        }

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    double tailRms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rms (buffer, channel, start, buffer.getNumSamples() - start);
    }

    // Side energy in the second half, so the filter warm-up does not skew it.
    double tailDifferenceRms (const juce::AudioBuffer<float>& buffer)
    {
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto difference = (double) buffer.getSample (0, start + i)
                                    - (double) buffer.getSample (1, start + i);
            sum += difference * difference;
        }

        return std::sqrt (sum / (double) length);
    }

    double sideRatio (const juce::AudioBuffer<float>& processed,
                      const juce::AudioBuffer<float>& reference)
    {
        const auto before = tailDifferenceRms (reference);
        const auto after = tailDifferenceRms (processed);

        return before > 1.0e-6 ? after / before : 0.0;
    }
}

int main()
{
    //==========================================================================
    // Neutral widths, no trim and full mix must reconstruct the input.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSideSignal (440.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        // The LR4 crossovers are allpass, so the neutral setting keeps the
        // magnitude but rotates phase around the crossovers.
        const auto before = tailRms (reference, 0) + tailRms (reference, 1);
        const auto after  = tailRms (buffer, 0) + tailRms (buffer, 1);

        check (std::abs (after / before - 1.0) < 0.01,
               "neutral widths keep the signal level unchanged");
    }

    //==========================================================================
    // Low width 0 collapses the low side content to mono.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        prepare (processor);

        auto buffer = makeSideSignal (60.0, juce::MathConstants<double>::pi, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto ratio = sideRatio (buffer, reference);

        check (tailDifferenceRms (reference) > 0.01, "the low test signal has side content");
        check (ratio < 0.25, "low width 0 % collapses 60 Hz side content");
    }

    //==========================================================================
    // The low width leaves high frequencies alone, which proves the split.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        prepare (processor);

        auto buffer = makeSideSignal (8000.0, juce::MathConstants<double>::pi, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto ratio = sideRatio (buffer, reference);

        check (ratio > 0.97 && ratio < 1.03,
               "low width does not touch 8 kHz side content");
    }

    //==========================================================================
    // Mid width 0 collapses side content between the crossovers.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midWidth, 0.0f);
        prepare (processor);

        auto buffer = makeSideSignal (1000.0, juce::MathConstants<double>::pi, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (sideRatio (buffer, reference) < 0.2,
               "mid width 0 % collapses 1 kHz side content");
    }

    //==========================================================================
    // High width 200 % opens the top end.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highWidth, 200.0f);
        prepare (processor);

        auto buffer = makeSideSignal (8000.0, juce::MathConstants<double>::pi, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto ratio = sideRatio (buffer, reference);

        check (ratio > 1.7, "high width 200 % widens 8 kHz side content");
    }

    //==========================================================================
    // Output trim is applied to the wet path, so -6 dB must halve the signal.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSideSignal (1000.0, 0.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0))
                            - juce::Decibels::gainToDecibels (tailRms (reference, 0));

        check (std::abs (gainDb + 6.0) < 0.1, "output -6 dB halves the wet signal");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal even while widening and trim are active.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        setParameterValue (processor, ParamIDs::highWidth, 200.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSideSignal (440.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSideSignal (440.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "the bypass parameter returns the dry signal");
    }

    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        prepare (processor);

        auto warmup = makeSideSignal (440.0, 0.7, 0.3);
        processAll (processor, warmup);

        auto buffer = makeSideSignal (440.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rms (buffer, 0, start, length)
                                          - rms (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Mono has no side signal, so width must not change it, but output still
    // applies.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowWidth, 0.0f);
        setParameterValue (processor, ParamIDs::highWidth, 200.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = juce::Decibels::gainToDecibels (tailRms (buffer, 0))
                            - juce::Decibels::gainToDecibels (tailRms (reference, 0));

        check (std::abs (gainDb - 6.0) < 0.1,
               "width is ignored on mono while output gain still applies");
    }

    //==========================================================================
    // A session saved with the bypass on starts bypassed, even with full trim.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::highWidth, 200.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSideSignal (440.0, 0.7, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMultibandImagerAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::lowWidth,      { 0.0f, 100.0f, 199.94f, 200.0f } },
            { ParamIDs::midWidth,      { 0.0f, 100.0f, 150.0f, 200.0f } },
            { ParamIDs::highWidth,     { 0.0f, 100.0f, 200.0f } },
            { ParamIDs::lowCrossover,  { 40.0f, 120.0f, 500.0f } },
            { ParamIDs::highCrossover, { 800.0f, 2500.0f, 12000.0f } },
            { ParamIDs::output,        { -24.0f, 0.0f, 6.0f, 24.0f } },
            { ParamIDs::mix,           { 0.0f, 100.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (testCase.id) + " text settles: "
                                     + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMultibandImagerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowWidth, 20.0f);
        setParameterValue (processor, ParamIDs::midWidth, 110.0f);
        setParameterValue (processor, ParamIDs::highWidth, 180.0f);
        setParameterValue (processor, ParamIDs::lowCrossover, 200.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 4000.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandImagerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* lowWidth = restored.getValueTreeState().getParameter (ParamIDs::lowWidth);
        auto* midWidth = restored.getValueTreeState().getParameter (ParamIDs::midWidth);
        auto* highWidth = restored.getValueTreeState().getParameter (ParamIDs::highWidth);
        auto* lowCrossover = restored.getValueTreeState().getParameter (ParamIDs::lowCrossover);
        auto* highCrossover = restored.getValueTreeState().getParameter (ParamIDs::highCrossover);

        check (std::abs (lowWidth->convertFrom0to1 (lowWidth->getValue()) - 20.0f) < 0.1f,
               "the low width survives a state round-trip");
        check (std::abs (midWidth->convertFrom0to1 (midWidth->getValue()) - 110.0f) < 0.1f,
               "the mid width survives a state round-trip");
        check (std::abs (highWidth->convertFrom0to1 (highWidth->getValue()) - 180.0f) < 0.1f,
               "the high width survives a state round-trip");
        check (std::abs (lowCrossover->convertFrom0to1 (lowCrossover->getValue()) - 200.0f) < 0.1f,
               "the low crossover survives a state round-trip");
        check (std::abs (highCrossover->convertFrom0to1 (highCrossover->getValue()) - 4000.0f) < 0.1f,
               "the high crossover survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstMultibandImagerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMultibandImagerAudioProcessorEditor> editor (
            static_cast<MyFirstMultibandImagerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 400);

            auto* lowWidthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lowWidthSlider"));
            auto* highCrossoverSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("highCrossoverSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (lowWidthSlider != nullptr && highCrossoverSlider != nullptr && mixSlider != nullptr,
                   "the low width, high crossover and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 400,
                   "640x400 is the smallest size the layout allows");

            if (lowWidthSlider != nullptr && highCrossoverSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::lowWidth, 25.0f);
                setParameterValue (editorProcessor, ParamIDs::highCrossover, 5000.0f);

                check (std::abs (lowWidthSlider->getValue() - 25.0) < 0.01,
                       "the low width parameter reaches its knob");
                check (std::abs (highCrossoverSlider->getValue() - 5000.0) < 0.01,
                       "the high crossover parameter reaches its knob");

                check (! lowWidthSlider->getBounds().intersects (highCrossoverSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
