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
    constexpr int windowLength = 1200;   // 25 ms, one eighth of a 4 Hz cycle

    void setParameterValue (MyFirstTremoloAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTremoloAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTremoloAudioProcessor& processor,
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

    int windowCount (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() / windowLength;
    }
}

int main()
{
    //==========================================================================
    // Depth 0 % has to be a true identity, not merely close.
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "depth 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the LFO is running.
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // Full depth must take the gain all the way down once per cycle.
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 4.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        double quietest = 0.0;
        double loudest = -120.0;

        for (int window = 1; window < windowCount (buffer); ++window)
        {
            const auto level = rmsDb (buffer, 0, window * windowLength, windowLength);
            quietest = juce::jmin (quietest, level);
            loudest = juce::jmax (loudest, level);
        }

        check (loudest - quietest > 20.0, "the LFO sweeps the gain over a wide range");
        check (loudest - tailRmsDb (reference, 0) < 1.0, "the top of the cycle keeps the input level");
    }

    //==========================================================================
    // Rate changes how quickly the gain falls: after 60 ms an 8 Hz LFO is much
    // further down its cycle than a 2 Hz one.
    {
        MyFirstTremoloAudioProcessor slow;
        MyFirstTremoloAudioProcessor fast;

        for (auto* processor : { &slow, &fast })
        {
            setParameterValue (*processor, ParamIDs::depth, 100.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        setParameterValue (slow, ParamIDs::rate, 2.0f);
        setParameterValue (fast, ParamIDs::rate, 8.0f);

        auto slowBuffer = makeSine (440.0, 0.5);
        auto fastBuffer = slowBuffer;

        processAll (slow, slowBuffer);
        processAll (fast, fastBuffer);

        const auto start = (int) (sampleRate * 0.06);

        const auto slowLevel = rmsDb (slowBuffer, 0, start, windowLength);
        const auto fastLevel = rmsDb (fastBuffer, 0, start, windowLength);

        check (slowLevel - fastLevel > 12.0, "a faster rate reaches the bottom of the cycle sooner");
    }

    //==========================================================================
    // Stereo 0 degrees keeps the channels identical; 180 degrees makes them
    // move in opposition (auto-pan).
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::stereo, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        bool channelsMatch = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            channelsMatch = channelsMatch
                            && ! (std::abs (buffer.getSample (0, i)
                                            - buffer.getSample (1, i)) > 0.0f);

        check (channelsMatch, "stereo 0 degrees keeps both channels identical");
    }

    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::stereo, 180.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0);
        processAll (processor, buffer);

        int loudestWindow = 1;
        double loudest = -120.0;

        for (int window = 1; window < windowCount (buffer); ++window)
        {
            const auto level = rmsDb (buffer, 0, window * windowLength, windowLength);

            if (level > loudest)
            {
                loudest = level;
                loudestWindow = window;
            }
        }

        const auto rightAtLoudest = rmsDb (buffer, 1, loudestWindow * windowLength, windowLength);

        check (rightAtLoudest < loudest - 20.0,
               "stereo 180 degrees puts the channels in opposition");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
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
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstTremoloAudioProcessor processor;

        for (const auto* id : { ParamIDs::rate, ParamIDs::depth, ParamIDs::stereo, ParamIDs::mix })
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
    // A session saved with the bypass on starts bypassed: the first block must
    // not ramp down from full wet.
    {
        MyFirstTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstTremoloAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 6.5f);
        setParameterValue (processor, ParamIDs::depth, 75.0f);
        setParameterValue (processor, ParamIDs::stereo, 120.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTremoloAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* rate = restored.getValueTreeState().getParameter (ParamIDs::rate);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);
        auto* stereo = restored.getValueTreeState().getParameter (ParamIDs::stereo);

        check (std::abs (rate->convertFrom0to1 (rate->getValue()) - 6.5f) < 0.05f,
               "the rate survives a state round-trip");
        check (std::abs (depth->convertFrom0to1 (depth->getValue()) - 75.0f) < 0.1f,
               "the depth survives a state round-trip");
        check (std::abs (stereo->convertFrom0to1 (stereo->getValue()) - 120.0f) < 0.5f,
               "the stereo offset survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstTremoloAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstTremoloAudioProcessorEditor> editor (
            static_cast<MyFirstTremoloAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 400);

            auto* rateSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rateSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr,
                   "the rate, depth and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 400,
                   "640x400 is the smallest size the layout allows");

            if (rateSlider != nullptr && depthSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::rate, 7.5f);
                setParameterValue (editorProcessor, ParamIDs::depth, 42.0f);

                check (std::abs (rateSlider->getValue() - 7.5f) < 0.01f,
                       "the rate parameter reaches its knob");
                check (std::abs (depthSlider->getValue() - 42.0f) < 0.01f,
                       "the depth parameter reaches its knob");

                check (! rateSlider->getBounds().intersects (depthSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
