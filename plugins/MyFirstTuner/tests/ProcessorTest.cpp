// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstdint>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTunerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTunerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTunerAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false,
                     int chunkSize = blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.3f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    waives::tuner::Reading detect (double frequency, float reference = 440.0f)
    {
        MyFirstTunerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::reference, reference);
        prepare (processor);

        auto buffer = makeSine (frequency, 0.4);
        processAll (processor, buffer);

        return processor.readPitch ();
    }

    bool isSilent (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (std::abs (buffer.getSample (channel, i)) > 1.0e-9f)
                    return false;

        return true;
    }
}

int main()
{
    //==========================================================================
    // The detector finds the fundamental of a sine across the range a tuner is
    // used for, with the note and cents that go with it.
    {
        struct Case { double frequency; int midiNote; const char* name; };

        const Case cases[] = {
            { 82.4069,  40, "E2" },
            { 110.0,    45, "A2" },
            { 261.6256, 60, "C4" },
            { 440.0,    69, "A4" },
            { 880.0,    81, "A5" },
        };

        for (const auto& testCase : cases)
        {
            const auto reading = detect (testCase.frequency);

            const auto message = juce::String ("a ")
                                     + juce::String (testCase.frequency, 1)
                                     + " Hz sine reads as " + testCase.name + ": "
                                     + juce::String (reading.frequency, 2) + " Hz, "
                                     + juce::String (reading.cents, 2) + " cents";

            check (reading.valid, message.toRawUTF8());
            check (reading.midiNote == testCase.midiNote,
                   (juce::String (testCase.name) + " maps to MIDI note "
                    + juce::String (testCase.midiNote)).toRawUTF8());

            const auto frequencyError = std::abs (reading.frequency - testCase.frequency);
            const auto tolerance = testCase.frequency * 0.0015;

            check (frequencyError < tolerance,
                   (juce::String (testCase.name) + " frequency is within 0.15 %").toRawUTF8());
            check (std::abs (reading.cents) < 2.5,
                   (juce::String (testCase.name) + " reads within 2.5 cents of equal temperament").toRawUTF8());
            check (reading.confidence > 0.8,
                   (juce::String (testCase.name) + " is detected with high confidence").toRawUTF8());
        }
    }

    //==========================================================================
    // A strong second harmonic must not make the detector report the octave.
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.4));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = 0.2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                      * 220.0 * i / sampleRate)
                             + 0.35f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                         * 440.0 * i / sampleRate);
        }

        MyFirstTunerAudioProcessor processor;
        prepare (processor);
        processAll (processor, buffer);

        const auto reading = processor.readPitch ();

        check (reading.valid && reading.midiNote == 57,
               "a 220 Hz note with a louder 440 Hz harmonic reads as A3, not A4");
    }

    //==========================================================================
    // A4 reference changes the note and cents readout.
    {
        const auto atReference = detect (432.0, 432.0f);
        check (atReference.valid && atReference.midiNote == 69,
               "432 Hz reads as A4 when the reference is 432 Hz");
        check (std::abs (atReference.cents) < 2.0,
               "432 Hz is in tune against a 432 Hz reference");

        const auto againstOld = detect (440.0, 432.0f);
        check (againstOld.valid && againstOld.midiNote == 69,
               "440 Hz still reads as A4 against a 432 Hz reference");
        check (againstOld.cents > 30.0 && againstOld.cents < 34.0,
               "440 Hz is about 32 cents sharp against a 432 Hz reference");
    }

    //==========================================================================
    // Silence and noise are rejected instead of producing a random note.
    {
        MyFirstTunerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.4));
        silence.clear ();
        processAll (processor, silence);

        check (! processor.readPitch ().valid, "silence produces no reading");

        juce::AudioBuffer<float> noise (2, (int) (sampleRate * 0.4));
        std::uint32_t state = 0x12345678u;

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = noise.getWritePointer (channel);

            for (int i = 0; i < noise.getNumSamples (); ++i)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                samples[i] = 0.2f * (float) (std::int32_t) state * 4.656613e-10f;
            }
        }

        processAll (processor, noise);
        check (! processor.readPitch ().valid, "white noise produces no reading");
    }

    //==========================================================================
    // A mono sum of a left-only signal is still tuned, and smaller blocks than
    // the analysis window work because the ring buffer accumulates.
    {
        MyFirstTunerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (330.0, 0.4);
        buffer.clear (1, 0, buffer.getNumSamples ());
        buffer.applyGain (2.0f);
        processAll (processor, buffer, false, 64);

        const auto reading = processor.readPitch ();

        check (reading.valid && reading.midiNote == 64,
               "E4 on the left channel only is detected through the mono sum");
        check (std::abs (reading.cents) < 2.5,
               "the left-only E4 reads in tune");
    }

    //==========================================================================
    // The audio output is a passthrough; mute and bypass only affect the
    // output, never the analysis.
    {
        MyFirstTunerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mute, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.4);

        processAll (processor, buffer);

        check (isSilent (buffer), "mute silences the output");
        check (processor.readPitch ().valid, "the tuner still analyses while muted");

        auto bypassBuffer = makeSine (440.0, 0.4);
        const auto bypassReference = bypassBuffer;

        setParameterValue (processor, ParamIDs::mute, 0.0f);
        processAll (processor, bypassBuffer, false);

        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mute, 1.0f);
        processAll (processor, bypassBuffer);

        check (buffersMatch (bypassBuffer, bypassReference),
               "bypass overrides mute and passes the signal through");

        auto hostBuffer = makeSine (440.0, 0.4);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);

        check (buffersMatch (hostBuffer, hostReference),
               "host bypass passes the signal through");
        check (processor.readPitch ().valid,
               "host bypass still feeds the analyser");

        auto passthrough = makeSine (440.0, 0.1);
        const auto passthroughReference = passthrough;

        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setParameterValue (processor, ParamIDs::mute, 0.0f);
        processAll (processor, passthrough);

        check (buffersMatch (passthrough, passthroughReference),
               "the normal audio path is a bit-exact passthrough");
    }

    //==========================================================================
    // A mono layout works and stays untouched.
    {
        MyFirstTunerAudioProcessor processor;
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.4));
        fillWithSine (buffer, 196.0, sampleRate);
        buffer.applyGain (0.3f);

        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a mono buffer passes through unchanged");

        const auto reading = processor.readPitch ();
        check (reading.valid && reading.midiNote == 55, "a mono G3 is detected");
    }

    //==========================================================================
    // Extreme and fast parameter changes never produce a non-finite reading.
    {
        MyFirstTunerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        bool finite = true;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::reference,
                               block % 2 == 0 ? 415.0f : 466.0f);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers (),
                                           buffer.getNumChannels (),
                                           block * blockSize, blockSize);
            juce::MidiBuffer midi;
            processor.processBlock (view, midi);

            const auto reading = processor.readPitch ();
            finite = finite && std::isfinite (reading.frequency)
                            && std::isfinite (reading.cents)
                            && std::isfinite (reading.confidence);
        }

        check (finite, "rapid reference changes keep the detector finite");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstTunerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::reference, 442.0f);
        setParameterValue (processor, ParamIDs::mute, 1.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTunerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData (), (int) state.getSize ());

        auto& apvts = restored.getValueTreeState ();
        auto* reference = apvts.getParameter (ParamIDs::reference);
        auto* mute = apvts.getParameter (ParamIDs::mute);
        auto* bypass = apvts.getParameter (ParamIDs::bypass);

        check (std::abs (reference->convertFrom0to1 (reference->getValue ()) - 442.0f) < 0.1f,
               "the reference survives a state round-trip");
        check (mute->getValue () > 0.5f, "mute survives a state round-trip");
        check (bypass->getValue () > 0.5f, "bypass survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstTunerAudioProcessor processor;

        for (const auto* id : { ParamIDs::reference, ParamIDs::mute, ParamIDs::bypass })
        {
            auto* parameter = processor.getValueTreeState ().getParameter (id);

            for (const auto value : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const auto first = parameter->getText (value, 32);
                const auto second = parameter->getText (parameter->getValueForText (first), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8 ());
            }
        }
    }

    //==========================================================================
    // Note naming.
    {
        check (juce::String (waives::tuner::noteName (69)) == "A", "MIDI 69 is A");
        check (juce::String (waives::tuner::noteName (60)) == "C", "MIDI 60 is C");
        check (juce::String (waives::tuner::noteName (61)) == "C#", "MIDI 61 is C#");
        check (juce::String (waives::tuner::noteName (58)) == "A#", "MIDI 58 is A#");
    }

    //==========================================================================
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide at the smallest allowed size.
    {
        MyFirstTunerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstTunerAudioProcessorEditor> editor (
            static_cast<MyFirstTunerAudioProcessorEditor*> (editorProcessor.createEditor ()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (480, 340);

            auto* referenceSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("referenceSlider"));
            auto* muteButton = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("muteButton"));
            auto* bypassButton = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("bypassButton"));
            auto* noteLabel = dynamic_cast<juce::Label*> (editor->findChildWithID ("noteLabel"));

            check (referenceSlider != nullptr && muteButton != nullptr
                       && bypassButton != nullptr && noteLabel != nullptr,
                   "the reference knob, both toggles and the note display are there");

            auto* constrainer = editor->getConstrainer ();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth () == 480
                       && constrainer->getMinimumHeight () == 340,
                   "480x340 is the smallest size the layout allows");

            if (referenceSlider != nullptr && muteButton != nullptr && bypassButton != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::reference, 442.0f);
                setParameterValue (editorProcessor, ParamIDs::mute, 1.0f);

                check (std::abs (referenceSlider->getValue () - 442.0) < 0.5,
                       "the reference parameter reaches its knob");
                check (muteButton->getToggleState (), "the mute parameter reaches its toggle");

                check (! referenceSlider->getBounds ().intersects (muteButton->getBounds ()),
                       "the knob and the toggles do not overlap at the minimum size");
                check (! muteButton->getBounds ().intersects (bypassButton->getBounds ()),
                       "the two toggles do not overlap at the minimum size");
            }

            editor.reset ();
        }

        editorProcessor.releaseResources ();
    }

    return waives::test::report ();
}
