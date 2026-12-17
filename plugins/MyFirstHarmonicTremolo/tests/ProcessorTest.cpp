// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int windowLength = 1200;   // 25 ms, one eighth of a 4 Hz cycle

    void setParameterValue (MyFirstHarmonicTremoloAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstHarmonicTremoloAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstHarmonicTremoloAudioProcessor& processor,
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

    std::vector<double> windowLevels (const juce::AudioBuffer<float>& buffer, int channel)
    {
        std::vector<double> levels;
        const auto windows = buffer.getNumSamples() / windowLength;

        for (int window = 0; window < windows; ++window)
            levels.push_back (rmsDb (buffer, channel, window * windowLength, windowLength));

        return levels;
    }

    int loudestWindow (const std::vector<double>& levels, int firstWindow = 1)
    {
        int best = firstWindow;
        double bestLevel = -120.0;

        for (int i = firstWindow; i < (int) levels.size(); ++i)
        {
            if (levels[(size_t) i] > bestLevel)
            {
                bestLevel = levels[(size_t) i];
                best = i;
            }
        }

        return best;
    }

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }
}

int main()
{
    //==========================================================================
    // Depth 0 % has to be a true identity, not merely close. The crossover sum
    // is not bit-identical to the input, so the wet path must switch to it.
    {
        MyFirstHarmonicTremoloAudioProcessor processor;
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
        MyFirstHarmonicTremoloAudioProcessor processor;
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
    // Full depth must take a band all the way down once per cycle.
    {
        MyFirstHarmonicTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::crossover, 700.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (100.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto levels = windowLevels (buffer, 0);
        const auto loudest = *std::max_element (levels.begin() + 1, levels.end());
        const auto quietest = *std::min_element (levels.begin() + 1, levels.end());

        check (loudest - quietest > 20.0, "the LFO sweeps a band over a wide range");
        check (loudest - tailRmsDb (reference, 0) < 1.0, "the top of the cycle keeps the input level");
    }

    //==========================================================================
    // The low and high bands must move in opposite directions: when the low
    // band is loud the high band is quiet.
    {
        MyFirstHarmonicTremoloAudioProcessor lowBand;
        MyFirstHarmonicTremoloAudioProcessor highBand;

        for (auto* processor : { &lowBand, &highBand })
        {
            setParameterValue (*processor, ParamIDs::rate, 2.0f);
            setParameterValue (*processor, ParamIDs::depth, 100.0f);
            setParameterValue (*processor, ParamIDs::crossover, 700.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        auto lowBuffer = makeSine (100.0, 1.0);
        auto highBuffer = makeSine (5000.0, 1.0);

        processAll (lowBand, lowBuffer);
        processAll (highBand, highBuffer);

        const auto lowLevels = windowLevels (lowBuffer, 0);
        const auto highLevels = windowLevels (highBuffer, 0);

        const auto lowLoudest = loudestWindow (lowLevels);
        const auto highLoudest = loudestWindow (highLevels);

        check (highLevels[(size_t) lowLoudest] < highLevels[(size_t) highLoudest] - 12.0,
               "the high band is quiet when the low band is loud");
    }

    //==========================================================================
    // Stereo 0 degrees keeps the channels identical; 180 degrees makes them
    // move in opposition.
    {
        MyFirstHarmonicTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::crossover, 700.0f);
        setParameterValue (processor, ParamIDs::stereo, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (100.0, 0.5);
        processAll (processor, buffer);

        bool channelsMatch = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            channelsMatch = channelsMatch
                            && ! (std::abs (buffer.getSample (0, i)
                                            - buffer.getSample (1, i)) > 0.0f);

        check (channelsMatch, "stereo 0 degrees keeps both channels identical");
    }

    {
        MyFirstHarmonicTremoloAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 2.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::crossover, 700.0f);
        setParameterValue (processor, ParamIDs::stereo, 180.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (100.0, 1.0);
        processAll (processor, buffer);

        const auto levels = windowLevels (buffer, 0);
        const auto loudest = loudestWindow (levels);
        const auto rightAtLoudest = rmsDb (buffer, 1, loudest * windowLength, windowLength);

        check (rightAtLoudest < levels[(size_t) loudest] - 20.0,
               "stereo 180 degrees puts the channels in opposition");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstHarmonicTremoloAudioProcessor processor;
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
        MyFirstHarmonicTremoloAudioProcessor processor;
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
        MyFirstHarmonicTremoloAudioProcessor processor;

        for (const auto* id : { ParamIDs::rate, ParamIDs::depth, ParamIDs::crossover,
                                ParamIDs::stereo, ParamIDs::mix })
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
        MyFirstHarmonicTremoloAudioProcessor processor;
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
        MyFirstHarmonicTremoloAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 6.5f);
        setParameterValue (processor, ParamIDs::depth, 75.0f);
        setParameterValue (processor, ParamIDs::crossover, 1200.0f);
        setParameterValue (processor, ParamIDs::stereo, 120.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstHarmonicTremoloAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* rate = restored.getValueTreeState().getParameter (ParamIDs::rate);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);
        auto* crossover = restored.getValueTreeState().getParameter (ParamIDs::crossover);
        auto* stereo = restored.getValueTreeState().getParameter (ParamIDs::stereo);

        check (std::abs (rate->convertFrom0to1 (rate->getValue()) - 6.5f) < 0.05f,
               "the rate survives a state round-trip");
        check (std::abs (depth->convertFrom0to1 (depth->getValue()) - 75.0f) < 0.1f,
               "the depth survives a state round-trip");
        check (std::abs (crossover->convertFrom0to1 (crossover->getValue()) - 1200.0f) < 2.0f,
               "the crossover survives a state round-trip");
        check (std::abs (stereo->convertFrom0to1 (stereo->getValue()) - 120.0f) < 0.5f,
               "the stereo offset survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstHarmonicTremoloAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstHarmonicTremoloAudioProcessorEditor> editor (
            static_cast<MyFirstHarmonicTremoloAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (720, 420);

            auto* rateSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rateSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* crossoverSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("crossoverSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (rateSlider != nullptr && depthSlider != nullptr
                       && crossoverSlider != nullptr && mixSlider != nullptr,
                   "the rate, depth, crossover and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 720
                       && constrainer->getMinimumHeight() == 420,
                   "720x420 is the smallest size the layout allows");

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
