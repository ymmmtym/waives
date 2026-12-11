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

    void setParameterValue (MyFirstDuckerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDuckerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    /** Enables the sidechain bus, so processBlock() expects four channels: the
        main pair followed by the key pair. */
    void prepareWithSidechain (MyFirstDuckerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);

        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());

        check (processor.setBusesLayout (layout), "a stereo main bus plus a stereo sidechain is accepted");

        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDuckerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f,
                                       int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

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

    /** Main channels first, key channels last. */
    juce::AudioBuffer<float> makeKeyedBuffer (double seconds, float mainAmplitude,
                                              float keyAmplitude, double keyFrequency)
    {
        auto buffer = makeSine (440.0, seconds, mainAmplitude, 4);

        for (int channel = 2; channel < 4; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);
            const auto increment = 2.0 * juce::MathConstants<double>::pi * keyFrequency / sampleRate;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = keyAmplitude * (float) std::sin (increment * i);
        }

        return buffer;
    }

    void setDuckingDefaults (MyFirstDuckerAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::depth, 12.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // A silent key must not touch the main signal at all.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 0.0f, 80.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (processor.isUsingSidechain(), "the detector reports the sidechain as its source");
        check (buffersMatch (buffer, reference), "a silent key leaves the main signal untouched");
    }

    //==========================================================================
    // A key at 0 dBFS with the threshold at -30 dBFS and 12 dB of depth must
    // pull the main signal down by 12 dB once the envelope has settled.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);

        auto buffer = makeKeyedBuffer (3.0, 0.5f, 1.0f, 80.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 11.0 && reduction < 12.5,
               "a key 30 dB over the threshold ducks by the 12 dB depth");
    }

    //==========================================================================
    // Depth 0 is no ducking, even with a loud key: the multiply has to be
    // exactly unity rather than merely close.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);
        setParameterValue (processor, ParamIDs::depth, 0.0f);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 1.0f, 80.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "depth 0 dB passes the signal through unchanged");
    }

    //==========================================================================
    // A key below the threshold is ignored.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 0.01f, 80.0);   // -40 dBFS key
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a key below the threshold does not duck");
    }

    //==========================================================================
    // The release time controls how fast the level returns after the key stops.
    {
        auto runWithRelease = [] (float releaseMs)
        {
            MyFirstDuckerAudioProcessor processor;
            prepareWithSidechain (processor);
            setDuckingDefaults (processor);
            setParameterValue (processor, ParamIDs::release, releaseMs);

            // 0.3 s of key, then 0.7 s of silence.
            auto buffer = makeKeyedBuffer (1.0, 0.5f, 1.0f, 80.0);

            for (int channel = 2; channel < 4; ++channel)
                buffer.clear (channel, (int) (sampleRate * 0.3), (int) (sampleRate * 0.7));

            const auto reference = buffer;
            processAll (processor, buffer);

            const auto start = (int) (sampleRate * 0.6);
            return rmsDb (reference, 0, start, (int) (sampleRate * 0.2))
                   - rmsDb (buffer, 0, start, (int) (sampleRate * 0.2));
        };

        const auto fastReduction = runWithRelease (20.0f);
        const auto slowReduction = runWithRelease (1000.0f);

        check (fastReduction < 1.0, "a 20 ms release has recovered 0.3 s after the key stops");
        check (slowReduction > fastReduction + 4.0, "a 1000 ms release still ducks where the fast one has recovered");
    }

    //==========================================================================
    // Hold keeps the ducking up after the key stops.
    {
        auto runWithHold = [] (float holdMs)
        {
            MyFirstDuckerAudioProcessor processor;
            prepareWithSidechain (processor);
            setDuckingDefaults (processor);
            setParameterValue (processor, ParamIDs::release, 20.0f);
            setParameterValue (processor, ParamIDs::hold, holdMs);

            auto buffer = makeKeyedBuffer (1.0, 0.5f, 1.0f, 80.0);

            for (int channel = 2; channel < 4; ++channel)
                buffer.clear (channel, (int) (sampleRate * 0.3), (int) (sampleRate * 0.7));

            const auto reference = buffer;
            processAll (processor, buffer);

            // 0.1 .. 0.25 s after the key stops.
            const auto start = (int) (sampleRate * 0.4);
            return rmsDb (reference, 0, start, (int) (sampleRate * 0.15))
                   - rmsDb (buffer, 0, start, (int) (sampleRate * 0.15));
        };

        const auto withoutHold = runWithHold (0.0f);
        const auto withHold = runWithHold (300.0f);

        check (withHold > withoutHold + 4.0, "300 ms of hold keeps ducking where 0 ms has released");
    }

    //==========================================================================
    // Stereo link: a key on one side only must duck both output channels by the
    // same amount.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);

        auto buffer = makeKeyedBuffer (1.0, 0.5f, 0.0f, 80.0);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto increment = 2.0 * juce::MathConstants<double>::pi * 80.0 / sampleRate;
            buffer.setSample (2, i, (float) std::sin (increment * i));
        }

        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto leftGainDb  = rmsDb (buffer, 0, start, length) - rmsDb (reference, 0, start, length);
        const auto rightGainDb = rmsDb (buffer, 1, start, length) - rmsDb (reference, 1, start, length);

        check (leftGainDb < -6.0, "the key on the left ducks the left channel");
        check (std::abs (leftGainDb - rightGainDb) < 0.05,
               "both channels receive the same gain reduction");
    }

    //==========================================================================
    // Without a sidechain bus the main input is the key, so the plugin still
    // ducks its own signal.
    {
        MyFirstDuckerAudioProcessor processor;
        prepare (processor);
        setDuckingDefaults (processor);

        auto buffer = makeSine (440.0, 2.0, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (! processor.isUsingSidechain(), "without a sidechain the main input is the key");
        check (reduction > 10.5 && reduction < 12.5,
               "the main input ducks itself when no sidechain is connected");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // The wet ramp takes 20 ms, so let it finish before measuring.
        auto warmup = makeKeyedBuffer (0.2, 0.5f, 1.0f, 80.0);
        processAll (processor, warmup);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 1.0f, 80.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 1.0f, 80.0);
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
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstDuckerAudioProcessor processor;
        prepareWithSidechain (processor);
        setDuckingDefaults (processor);

        auto buffer = makeKeyedBuffer (0.5, 0.5f, 1.0f, 80.0);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 6.0f, "the meter reports the ducking");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDuckerAudioProcessor processor;

        for (const auto* id : { ParamIDs::attack, ParamIDs::release, ParamIDs::hold })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 9.96f, 20.0f, 99.96f, 150.0f, 999.94f, 999.99f, 2000.0f })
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
    // Bus layouts: mono and stereo mains are fine, an odd sidechain is not, and
    // the main input has to match the output.
    {
        MyFirstDuckerAudioProcessor processor;

        auto makeFull = [] (const juce::AudioChannelSet& main, const juce::AudioChannelSet& key)
        {
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add (main);
            layout.inputBuses.add (key);
            layout.outputBuses.add (main);
            return layout;
        };

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "a mono main bus with a mono sidechain is supported");

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "a stereo main bus with a stereo sidechain is supported");

        check (processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled())),
               "a disabled sidechain is supported");

        check (! processor.isBusesLayoutSupported (
                   makeFull (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::create5point1())),
               "a 5.1 sidechain is rejected");

        juce::AudioProcessor::BusesLayout mismatched;
        mismatched.inputBuses.add (juce::AudioChannelSet::stereo());
        mismatched.outputBuses.add (juce::AudioChannelSet::mono());

        check (! processor.isBusesLayoutSupported (mismatched),
               "a stereo input with a mono output is rejected");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDuckerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::depth, 7.5f);
        setParameterValue (processor, ParamIDs::hold, 120.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDuckerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (depth->convertFrom0to1 (depth->getValue()) - 7.5f) < 0.1f,
               "the depth survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstDuckerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDuckerAudioProcessorEditor> editor (
            static_cast<MyFirstDuckerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 380);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* holdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("holdSlider"));

            check (thresholdSlider != nullptr && depthSlider != nullptr && holdSlider != nullptr,
                   "the threshold, depth and hold knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 380,
                   "620x380 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && depthSlider != nullptr && holdSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);
                setParameterValue (editorProcessor, ParamIDs::depth, 8.5f);

                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (depthSlider->getValue() - 8.5) < 0.01,
                       "the depth parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (depthSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
                check (! depthSlider->getBounds().intersects (holdSlider->getBounds()),
                       "the last knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
