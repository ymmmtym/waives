// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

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

    void setParameterValue (MyFirstChordDetectorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstChordDetectorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstChordDetectorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    /** Equal-tempered notes added together, one cycle each. */
    juce::AudioBuffer<float> makeChord (const std::vector<double>& notes,
                                        double seconds,
                                        float amplitudePerNote)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        // AudioBuffer allocates without zeroing, and the partials are added
        // into it; without this the heap residue is part of the chord.
        buffer.clear();

        for (const auto note : notes)
        {
            juce::AudioBuffer<float> partial (2, buffer.getNumSamples());
            fillWithSine (partial, note, sampleRate);
            partial.applyGain (amplitudePerNote);
            buffer.addFrom (0, 0, partial, 0, 0, buffer.getNumSamples());
            buffer.addFrom (1, 0, partial, 1, 0, buffer.getNumSamples());
        }

        return buffer;
    }
}

int main()
{
    {
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeChord ({ 261.63, 329.63, 392.00 }, 0.5, 0.2f);
        processAll (processor, buffer);

        check (processor.pullAnalysis(), "one full analysis window is available");
        const auto chord = processor.getChord();

        check (chord.root == 0, "a C major triad is rooted on C");
        check (! chord.minor, "a C major triad is not minor");
        check (chord.score > 0.7f, "most of the chroma energy fits a C major template");
        check (waives::chord::chordName (chord) == "C", "the chord reads as 'C'");
    }

    {
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeChord ({ 220.00, 261.63, 329.63 }, 0.5, 0.2f);
        processAll (processor, buffer);
        processor.pullAnalysis();

        const auto chord = processor.getChord();

        check (chord.root == 9, "an A minor triad is rooted on A");
        check (chord.minor, "an A minor triad reports a minor third");
        check (waives::chord::chordName (chord) == "Am", "the chord reads as 'Am'");
    }

    {
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        // A single note fits only one of the three template bins, so it must
        // not be reported as a chord.
        auto buffer = makeChord ({ 392.00 }, 0.5, 0.4f);
        processAll (processor, buffer);
        processor.pullAnalysis();

        check (processor.getChord().root < 0, "a bare single note is not a chord");
        check (waives::chord::chordName (processor.getChord()) == "-",
               "no chord reads as '-'");
    }

    {
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.5));
        silence.clear();
        processAll (processor, silence);

        check (processor.pullAnalysis(), "silence still fills an analysis window");
        check (processor.getChord().root < 0, "silence reports no chord");
    }

    {
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        // A stricter threshold still accepts a full triad but rejects a power
        // chord, which has no third.
        setParameterValue (processor, ParamIDs::sensitivity, 70.0f);

        auto buffer = makeChord ({ 261.63, 329.63, 392.00 }, 0.5, 0.2f);
        processAll (processor, buffer);
        processor.pullAnalysis();

        check (processor.getChord().root == 0, "the strict setting still finds C major");
    }

    {
        // Root and fifth only: no third, so it is not a minor or major triad.
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sensitivity, 70.0f);

        auto buffer = makeChord ({ 261.63, 392.00 }, 0.5, 0.2f);
        processAll (processor, buffer);
        processor.pullAnalysis();

        check (processor.getChord().root < 0, "a power chord is not reported as a triad");
    }

    {
        // The analyser must not touch the audio it listens to.
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, sampleRate);

        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);

        float largest = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                largest = juce::jmax (largest, std::abs (buffer.getSample (channel, i)
                                                         - reference.getSample (channel, i)));

        check (largest <= 1.0e-6f, "processBlock passes the audio through untouched");
    }

    {
        // Host bypass is a different entry point and must be just as inert.
        MyFirstChordDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 1024);
        fillWithSine (buffer, 1000.0, sampleRate);

        const auto before = buffer.getSample (0, 100) + buffer.getSample (1, 700);

        juce::MidiBuffer midi;
        processor.processBlockBypassed (buffer, midi);

        check (std::abs (before - (buffer.getSample (0, 100) + buffer.getSample (1, 700)))
                   <= 1.0e-6f,
               "host bypass leaves the samples alone");
    }

    {
        MyFirstChordDetectorAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo())),
               "a mono-to-stereo layout is rejected");
    }

    {
        // The sensitivity has to survive a session round trip.
        std::unique_ptr<MyFirstChordDetectorAudioProcessor> processor (
            new MyFirstChordDetectorAudioProcessor());

        prepare (*processor);
        setParameterValue (*processor, ParamIDs::sensitivity, 82.0f);

        juce::MemoryBlock state;
        processor->getStateInformation (state);

        processor.reset (new MyFirstChordDetectorAudioProcessor());
        prepare (*processor);
        processor->setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (processor->getValueTreeState().getRawParameterValue (
                             ParamIDs::sensitivity)->load() - 82.0f) < 0.01f,
               "the sensitivity survives save and reload");
    }

    return waives::test::report();
}
