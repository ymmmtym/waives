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

    void setParameterValue (MyFirstMultibandGateAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandGateAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandGateAudioProcessor& processor,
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

    // The second half of the buffer: past the split's start-up transient and
    // past the gate's settling time.
    int steadyStart (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }

    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    double levelChangeDb (const juce::AudioBuffer<float>& reference,
                          const juce::AudioBuffer<float>& processed,
                          int channel = 0)
    {
        return rmsDb (processed, channel, steadyStart (processed), steadyLength (processed))
               - rmsDb (reference, channel, steadyStart (reference), steadyLength (reference));
    }

    void configure (MyFirstMultibandGateAudioProcessor& processor,
                    float thresholdDb, float rangeDb,
                    float attackMs = 2.0f, float releaseMs = 150.0f)
    {
        setParameterValue (processor, ParamIDs::threshold, thresholdDb);
        setParameterValue (processor, ParamIDs::range, rangeDb);
        setParameterValue (processor, ParamIDs::attack, attackMs);
        setParameterValue (processor, ParamIDs::release, releaseMs);
    }
}

int main()
{
    //==========================================================================
    // A loud tone in the mid band opens that gate and keeps its level.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 40.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.8, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = levelChangeDb (reference, buffer);

        check (std::abs (change) < 1.0,
               "a -6 dBFS tone at 1 kHz passes through the mid band at its level");
    }

    //==========================================================================
    // A quiet tone falls below the threshold and is turned down by the range.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 60.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.2, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = levelChangeDb (reference, buffer);

        check (change < -45.0,
               "a -60 dBFS tone is gated down by the full 60 dB range");
    }

    //==========================================================================
    // Each band is gated on its own content: loud low and high tones pass.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 40.0f);

        prepare (processor);

        auto lowTone = makeSine (60.0, 0.8, 0.5f);
        const auto lowReference = lowTone;
        processAll (processor, lowTone);

        auto highTone = makeSine (6000.0, 0.8, 0.5f);
        const auto highReference = highTone;
        processAll (processor, highTone);

        const auto lowChange = levelChangeDb (lowReference, lowTone);
        const auto highChange = levelChangeDb (highReference, highTone);

        check (std::abs (lowChange) < 1.5,
               "a loud 60 Hz tone keeps its level with the low band open");
        check (std::abs (highChange) < 1.5,
               "a loud 6 kHz tone keeps its level with the high band open");
    }

    //==========================================================================
    // A quiet low tone is gated even though the high bands are silent.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 60.0f);

        prepare (processor);

        auto buffer = makeSine (60.0, 1.2, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (levelChangeDb (reference, buffer) < -40.0,
               "a quiet 60 Hz tone is gated in the low band only");
    }

    //==========================================================================
    // The detector is stereo linked: a loud side holds the gate open for the
    // quiet side, so the image does not shift.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 40.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.8, 0.5f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.002f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (levelChangeDb (reference, buffer, 1) > -1.0,
               "the quiet right channel stays open while the left is loud");
    }

    //==========================================================================
    // Attack: a burst opens the gate within a few tens of milliseconds.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 60.0f, 2.0f, 150.0f);

        prepare (processor);

        // Close the gate on silence first.
        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.4));
        silence.clear();
        processAll (processor, silence);

        check (processor.getGainReductionDb() > 30.0f,
               "the gate is closed after a stretch of silence");

        auto burst = makeSine (1000.0, 0.08, 0.5f);
        const auto reference = burst;

        processAll (processor, burst);

        const auto start = burst.getNumSamples() - (int) (sampleRate * 0.02);
        const auto length = burst.getNumSamples() - start;
        const auto change = rmsDb (burst, 0, start, length) - rmsDb (reference, 0, start, length);

        check (change > -2.0, "the gate reopens within the first 80 ms of a burst");
    }

    //==========================================================================
    // Range 0 dB switches the gate off and leaves the audio untouched.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "range 0 dB is a bit-transparent passthrough");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.001f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.001f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // Listen solos one band without the gate's gain.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -30.0f, 60.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        prepare (processor);

        auto lowTone = makeSine (60.0, 0.6, 0.5f);
        const auto lowReference = lowTone;
        processAll (processor, lowTone);

        auto highTone = makeSine (6000.0, 0.6, 0.5f);
        const auto highReference = highTone;
        processAll (processor, highTone);

        check (std::abs (levelChangeDb (lowReference, lowTone)) < 1.5,
               "listen Low passes a 60 Hz tone");
        check (levelChangeDb (highReference, highTone) < -30.0,
               "listen Low rejects a 6 kHz tone");

        setParameterValue (processor, ParamIDs::listen, 3.0f);

        auto highSolo = makeSine (6000.0, 0.6, 0.5f);
        const auto highSoloReference = highSolo;
        processAll (processor, highSolo);

        check (std::abs (levelChangeDb (highSoloReference, highSolo)) < 1.5,
               "listen High passes a 6 kHz tone");
    }

    //==========================================================================
    // Silence stays silent and extreme settings stay finite.
    {
        MyFirstMultibandGateAudioProcessor processor;
        configure (processor, -80.0f, 80.0f, 0.1f, 5.0f);

        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();
        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-9f;

        check (allZero, "silence in produces silence out");

        auto buffer = makeSine (220.0, 0.5, 0.5f);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::lowSplit, block % 2 == 0 ? 40.0f : 800.0f);
            setParameterValue (processor, ParamIDs::highSplit, block % 2 == 0 ? 400.0f : 16000.0f);
            setParameterValue (processor, ParamIDs::threshold, block % 2 == 0 ? -80.0f : 0.0f);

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

        const auto message = juce::String ("rapid retuning stays finite and bounded (peak ")
                                 + juce::String (peak, 3) + ")";

        check (finite && peak < 2.0f, message.toRawUTF8());
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMultibandGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::lowSplit, 300.0f);
        setParameterValue (processor, ParamIDs::highSplit, 4000.0f);
        setParameterValue (processor, ParamIDs::threshold, -42.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);
        setParameterValue (processor, ParamIDs::attack, 8.0f);
        setParameterValue (processor, ParamIDs::release, 400.0f);
        setParameterValue (processor, ParamIDs::listen, 2.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandGateAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto valueOf = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::lowSplit) - 300.0f) < 1.0f,
               "the low split survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::highSplit) - 4000.0f) < 5.0f,
               "the high split survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::threshold) - -42.0f) < 0.2f,
               "the threshold survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::range) - 24.0f) < 0.2f,
               "the range survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::listen) - 2.0f) < 0.01f,
               "the listen choice survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMultibandGateAudioProcessor processor;

        for (const auto* id : { ParamIDs::lowSplit, ParamIDs::highSplit, ParamIDs::threshold,
                                ParamIDs::range, ParamIDs::attack, ParamIDs::release,
                                ParamIDs::listen })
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
        MyFirstMultibandGateAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMultibandGateAudioProcessorEditor> editor (
            static_cast<MyFirstMultibandGateAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 380);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("thresholdSlider"));
            auto* releaseSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("releaseSlider"));
            auto* listenBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("listenBox"));

            check (thresholdSlider != nullptr && releaseSlider != nullptr && listenBox != nullptr,
                   "the threshold and release knobs and the listen menu are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 380,
                   "560x380 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && releaseSlider != nullptr && listenBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -45.0f);
                setParameterValue (editorProcessor, ParamIDs::release, 250.0f);
                setParameterValue (editorProcessor, ParamIDs::listen, 1.0f);

                check (std::abs (thresholdSlider->getValue() - -45.0) < 0.2,
                       "the threshold parameter reaches its knob");
                check (std::abs (releaseSlider->getValue() - 250.0) < 1.0,
                       "the release parameter reaches its knob");
                check (listenBox->getSelectedItemIndex() == 1,
                       "the listen parameter reaches its menu");

                check (! thresholdSlider->getBounds().intersects (releaseSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
