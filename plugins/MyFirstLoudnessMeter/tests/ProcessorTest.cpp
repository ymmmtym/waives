// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.
//
// The expected LUFS values come from ITU-R BS.1770-4: a 997 Hz sine at full
// scale in one channel reads -3.01 LUFS, and -20 dBFS in two channels reads
// -20.0 LUFS. Those two anchors pin down the K-weighting, the channel sum and
// the -0.691 offset.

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

    void setParameterValue (MyFirstLoudnessMeterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstLoudnessMeterAudioProcessor& processor,
                  int channels = 2,
                  int samplesPerBlock = blockSize)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, samplesPerBlock);
        processor.prepareToPlay (sampleRate, samplesPerBlock);
    }

    void processAll (MyFirstLoudnessMeterAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int samplesPerBlock = blockSize,
                     bool hostBypass = false)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += samplesPerBlock)
        {
            const auto length = juce::jmin (samplesPerBlock,
                                            buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude, int channels = 1)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    bool near (float actual, float expected, float tolerance)
    {
        return std::abs (actual - expected) <= tolerance;
    }

    juce::String describe (const char* what, float actual, float expected)
    {
        return juce::String (what) + " (got " + juce::String (actual, 2)
                   + ", expected " + juce::String (expected, 2) + ")";
    }
}

int main()
{
    //==========================================================================
    // A meter must not touch the audio, in either bypass route.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.25f, 2);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the meter passes the signal through untouched");

        auto bypassed = makeSine (440.0, 0.5, 0.25f, 2);
        const auto bypassedReference = bypassed;

        processAll (processor, bypassed, blockSize, true);
        check (buffersMatch (bypassed, bypassedReference),
               "the host bypass also passes the signal through untouched");
    }

    //==========================================================================
    // The standard's reference point: 0 dBFS 997 Hz in one channel is
    // -3.01 LUFS.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (997.0, 5.0, 1.0f, 1);
        processAll (processor, buffer);

        check (near (processor.getMomentaryLufs(), -3.01f, 0.2f),
               describe ("momentary loudness of 0 dBFS mono 997 Hz", processor.getMomentaryLufs(), -3.01f).toRawUTF8());
        check (near (processor.getShortTermLufs(), -3.01f, 0.2f),
               describe ("short-term loudness of 0 dBFS mono 997 Hz", processor.getShortTermLufs(), -3.01f).toRawUTF8());
        check (near (processor.getIntegratedLufs(), -3.01f, 0.2f),
               describe ("integrated loudness of 0 dBFS mono 997 Hz", processor.getIntegratedLufs(), -3.01f).toRawUTF8());
    }

    //==========================================================================
    // Channel sum and level scaling: -20 dBFS in both channels is -20 LUFS.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor, 2);

        auto buffer = makeSine (997.0, 5.0, 0.1f, 2);
        processAll (processor, buffer);

        check (near (processor.getIntegratedLufs(), -20.0f, 0.2f),
               describe ("integrated loudness of -20 dBFS stereo", processor.getIntegratedLufs(), -20.0f).toRawUTF8());
        const auto peakDb = processor.readPeakDb();
        check (near (peakDb, -20.0f, 0.1f),
               describe ("sample peak of -20 dBFS", peakDb, -20.0f).toRawUTF8());
    }

    //==========================================================================
    // The result must not depend on how the host slices the stream.
    {
        const auto integratedWithBlockSize = [] (int samplesPerBlock)
        {
            MyFirstLoudnessMeterAudioProcessor processor;
            prepare (processor, 1, samplesPerBlock);

            auto buffer = makeSine (997.0, 2.0, 0.5f, 1);
            processAll (processor, buffer, samplesPerBlock);

            return processor.getIntegratedLufs();
        };

        const auto large = integratedWithBlockSize (512);
        const auto small = integratedWithBlockSize (64);

        check (std::abs (large - small) < 0.05f,
               describe ("integrated loudness is independent of the block size", small, large).toRawUTF8());
    }

    //==========================================================================
    // Momentary loudness needs a full 400 ms window before it reports.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor, 1);

        auto partial = makeSine (997.0, 0.3, 1.0f, 1);
        processAll (processor, partial);

        check (processor.getMomentaryLufs() <= waives::dsp::LoudnessMeter::silenceLufs + 0.5f,
               "momentary loudness stays silent before the window is full");

        auto rest = makeSine (997.0, 0.2, 1.0f, 1);
        processAll (processor, rest);

        check (near (processor.getMomentaryLufs(), -3.01f, 0.3f),
               describe ("momentary loudness after 500 ms", processor.getMomentaryLufs(), -3.01f).toRawUTF8());
    }

    //==========================================================================
    // Integrated loudness ignores silence, and resetting clears it.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor, 1);

        auto tone = makeSine (997.0, 2.0, 1.0f, 1);
        processAll (processor, tone);

        const auto beforeSilence = processor.getIntegratedLufs();

        auto silence = juce::AudioBuffer<float> (1, (int) (sampleRate * 3.0));
        silence.clear();
        processAll (processor, silence);

        // The blocks that straddle the tone/silence boundary still count (they
        // are within 10 LU of the tone), so allow a few tenths of a unit.
        check (processor.getIntegratedLufs() > -3.6f && processor.getIntegratedLufs() < -2.9f,
               describe ("silence does not drag the integrated loudness down",
                         processor.getIntegratedLufs(), beforeSilence).toRawUTF8());

        processor.requestIntegratedReset();
        auto shortSilence = juce::AudioBuffer<float> (1, (int) (sampleRate * 0.2));
        shortSilence.clear();
        processAll (processor, shortSilence);

        check (processor.getIntegratedLufs() <= waives::dsp::LoudnessMeter::silenceLufs + 0.5f,
               "reset clears the integrated measurement");
    }

    //==========================================================================
    // The peak meter holds its maximum until it is read.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (440.0, 0.2, 0.5f, 1);
        processAll (processor, buffer);

        const auto first = processor.readPeakDb();
        const auto second = processor.readPeakDb();

        check (near (first, -6.02f, 0.1f),
               describe ("the peak meter reports the sample peak", first, -6.02f).toRawUTF8());
        check (second <= waives::dsp::LoudnessMeter::silenceLufs + 0.5f,
               "reading the peak meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        auto* parameter = processor.getValueTreeState().getParameter (ParamIDs::target);

        for (const auto value : { -36.0f, -23.4f, -14.0f, -5.0f })
        {
            const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
            const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
            const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

            const auto message = juce::String ("target text settles: ") + first + " -> " + second;
            check (first == second, message.toRawUTF8());
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstLoudnessMeterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::target, -20.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstLoudnessMeterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* target = restored.getValueTreeState().getParameter (ParamIDs::target);

        check (std::abs (target->convertFrom0to1 (target->getValue()) + 20.5f) < 0.1f,
               "the target survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the readouts exist, the target reaches its slider and
    // the smallest allowed size keeps the readouts apart.
    {
        MyFirstLoudnessMeterAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstLoudnessMeterAudioProcessorEditor> editor (
            static_cast<MyFirstLoudnessMeterAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 360);

            auto* momentary = dynamic_cast<juce::Label*> (editor->findChildWithID ("momentaryValue"));
            auto* integrated = dynamic_cast<juce::Label*> (editor->findChildWithID ("integratedValue"));
            auto* peak = dynamic_cast<juce::Label*> (editor->findChildWithID ("peakValue"));
            auto* target = dynamic_cast<juce::Slider*> (editor->findChildWithID ("targetSlider"));
            auto* reset = dynamic_cast<juce::TextButton*> (editor->findChildWithID ("resetButton"));

            check (momentary != nullptr && integrated != nullptr && peak != nullptr,
                   "the momentary, integrated and peak readouts are there");
            check (target != nullptr && reset != nullptr,
                   "the target slider and the reset button are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 320,
                   "560x320 is the smallest size the layout allows");

            if (momentary != nullptr && integrated != nullptr && target != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::target, -9.0f);

                check (std::abs (target->getValue() + 9.0) < 0.01,
                       "the target parameter reaches its slider");

                check (! momentary->getBounds().intersects (integrated->getBounds()),
                       "the readouts do not overlap");
            }

            if (reset != nullptr && reset->onClick != nullptr)
            {
                auto buffer = makeSine (997.0, 1.0, 0.5f, 2);
                processAll (editorProcessor, buffer);

                check (editorProcessor.getIntegratedLufs() > -10.0f,
                       "the editor's processor has measured something");

                // The button posts a command message, so invoke its handler
                // directly instead of waiting for a message loop.
                reset->onClick();

                auto silence = juce::AudioBuffer<float> (2, (int) (sampleRate * 0.2));
                silence.clear();
                processAll (editorProcessor, silence);

                const auto afterReset = editorProcessor.getIntegratedLufs();
                check (afterReset <= waives::dsp::LoudnessMeter::silenceLufs + 0.5f,
                       describe ("the reset button clears the integrated measurement",
                                 afterReset, waives::dsp::LoudnessMeter::silenceLufs).toRawUTF8());
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
