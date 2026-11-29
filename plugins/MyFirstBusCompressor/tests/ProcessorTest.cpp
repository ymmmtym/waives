// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "CompressorElements.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstdio>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstBusCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void processAll (MyFirstBusCompressorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int blockLength)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockLength)
        {
            const auto length = juce::jmin (blockLength, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / length), -120.0);
    }

    // A compressor that is transparent for the whole block, so a comparison is
    // about the bypass or the mix path only.
    void makeTransparent (MyFirstBusCompressorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 10.0f);
        setParameterValue (processor, ParamIDs::release, 120.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        setParameterValue (processor, ParamIDs::makeup, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }
}

int main()
{
    MyFirstBusCompressorAudioProcessor processor;
    processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    processor.prepareToPlay (sampleRate, blockSize);

    //==========================================================================
    // The gain computer on its own: hard knee, soft knee, below threshold.
    {
        check (std::abs (waives::compressor::gainReductionDb (0.0f, -20.0f, 4.0f, 0.0f) - 15.0f) < 1.0e-4f,
               "a 4:1 ratio 20 dB over a hard knee gives 15 dB of reduction");
        check (std::abs (waives::compressor::gainReductionDb (-30.0f, -20.0f, 4.0f, 0.0f)) < 1.0e-6f,
               "nothing below the threshold is reduced");
        check (std::abs (waives::compressor::gainReductionDb (-20.0f, -20.0f, 4.0f, 6.0f) - 0.5625f) < 1.0e-4f,
               "a 6 dB knee is halfway to the straight line at the threshold");
    }

    //==========================================================================
    // Below the threshold the plugin is a straight wire (0 dB makeup).
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -10.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto input = makeSine (1000.0, 1.0);
        input.applyGain (0.05f);
        auto output = input;

        processAll (processor, output, blockSize);

        check (buffersMatch (input, output, 1.0e-6f),
               "a signal below the threshold comes out unchanged");
        check (processor.getGainReductionDb() <= 0.0f,
               "the meter shows no reduction below the threshold");
    }

    //==========================================================================
    // Above the threshold: the level drops by the gain computer's answer.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto buffer = makeSine (1000.0, 1.5);
        const auto inputLevel = rmsDb (buffer, 0, (int) (sampleRate * 0.8), (int) (sampleRate * 0.5));

        processAll (processor, buffer, blockSize);

        const auto outputLevel = rmsDb (buffer, 0, (int) (sampleRate * 0.8), (int) (sampleRate * 0.5));

        check (std::abs ((inputLevel - outputLevel) - 15.0) < 2.0,
               "a 0 dBFS sine 20 dB over a 4:1 hard knee drops by about 15 dB");

        const auto reported = processor.getGainReductionDb();
        check (reported > 10.0f && reported < 20.0f,
               "the gain reduction meter reports the same reduction");
    }

    //==========================================================================
    // A higher ratio compresses more, a lower one less.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameterValue (processor, ParamIDs::ratio, 2.0f);

        auto gentle = makeSine (1000.0, 1.2, 1);
        processAll (processor, gentle, blockSize);
        const auto gentleLevel = rmsDb (gentle, 0, (int) (sampleRate * 0.7), (int) (sampleRate * 0.4));

        setParameterValue (processor, ParamIDs::ratio, 8.0f);

        auto firm = makeSine (1000.0, 1.2, 1);
        processAll (processor, firm, blockSize);
        const auto firmLevel = rmsDb (firm, 0, (int) (sampleRate * 0.7), (int) (sampleRate * 0.4));

        check (firmLevel < gentleLevel - 5.0,
               "8:1 compresses more than 2:1");
    }

    //==========================================================================
    // Makeup gain is applied after the gain computer.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        setParameterValue (processor, ParamIDs::makeup, 12.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto buffer = makeSine (1000.0, 1.0);
        buffer.applyGain (0.1f);
        const auto inputLevel = rmsDb (buffer, 0, (int) (sampleRate * 0.3), (int) (sampleRate * 0.4));

        processAll (processor, buffer, blockSize);

        const auto outputLevel = rmsDb (buffer, 0, (int) (sampleRate * 0.3), (int) (sampleRate * 0.4));

        check (std::abs ((outputLevel - inputLevel) - 12.0) < 0.2,
               "12 dB of makeup raises a below-threshold signal by 12 dB");
    }

    //==========================================================================
    // Release: the gain comes back once the loud part is over.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);

        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto loud = makeSine (1000.0, 0.5, 1);
        processAll (processor, loud, blockSize);

        const auto reductionWhileLoud = processor.getGainReductionDb();
        check (reductionWhileLoud > 5.0f, "a loud signal drives gain reduction");

        // Quiet tail, well below the threshold: the detector has to let go.
        auto quiet = makeSine (1000.0, 0.6, 1);
        quiet.applyGain (0.01f);
        auto quietReference = quiet;

        processAll (processor, quiet, blockSize);

        // The meter holds the peak of everything since the last read, and the
        // first quiet block still carried the loud reduction, so read once to
        // clear it and measure a fresh stretch.
        processor.getGainReductionDb();

        auto settled = makeSine (1000.0, 0.3, 1);
        settled.applyGain (0.01f);
        processAll (processor, settled, blockSize);

        check (processor.getGainReductionDb() < 0.5f,
               "the release brings the reduction back to zero");

        // Measure the last quarter, after the release has finished.
        const auto start = (int) (sampleRate * 0.45);
        const auto length = (int) (sampleRate * 0.15);
        check (std::abs (rmsDb (quiet, 0, start, length) - rmsDb (quietReference, 0, start, length)) < 0.5,
               "a quiet signal is untouched once the release has run");
    }

    //==========================================================================
    // Stereo link: one loud channel turns both down.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto buffer = makeSine (1000.0, 1.2);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 1.0f);      // left at 0 dBFS
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.03f);     // right about -30 dBFS

        const auto rightInput = rmsDb (buffer, 1, (int) (sampleRate * 0.7), (int) (sampleRate * 0.4));

        processAll (processor, buffer, blockSize);

        const auto rightOutput = rmsDb (buffer, 1, (int) (sampleRate * 0.7), (int) (sampleRate * 0.4));

        check (rightOutput < rightInput - 8.0,
               "a loud left channel ducks the quiet right channel too");
    }

    //==========================================================================
    // Sidechain high-pass: low frequencies stop driving the detector.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        auto lowSidechain = makeSine (40.0, 1.0, 1);
        processAll (processor, lowSidechain, blockSize);
        const auto reductionWithLowSidechain = processor.getGainReductionDb();

        setParameterValue (processor, ParamIDs::sidechain, 400.0f);

        // Let the detector forget the previous run before measuring.
        auto settle = makeSine (40.0, 0.4, 1);
        processAll (processor, settle, blockSize);
        processor.getGainReductionDb();

        auto highSidechain = makeSine (40.0, 1.0, 1);
        processAll (processor, highSidechain, blockSize);
        const auto reductionWithHighSidechain = processor.getGainReductionDb();

        check (reductionWithLowSidechain > 8.0f,
               "a 40 Hz tone drives the detector with a low sidechain");
        check (reductionWithHighSidechain < reductionWithLowSidechain - 6.0f,
               "a high sidechain high-pass keeps the bass out of the detector");
    }

    //==========================================================================
    // Mix at 0 % is the untouched input, so parallel compression can be dialled
    // in without a second track.
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto input = makeSine (1000.0, 1.0);
        auto output = input;

        processAll (processor, output, blockSize);

        check (buffersMatch (input, output, 1.0e-6f),
               "mix at 0 % passes the input through unchanged");
    }

    //==========================================================================
    // Both bypass paths: the parameter and the host's processBlockBypassed().
    {
        makeTransparent (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        auto input = makeSine (1000.0, 1.0);
        auto output = input;

        processAll (processor, output, blockSize);

        check (buffersMatch (input, output, 1.0e-6f),
               "the bypass parameter passes the input through unchanged");

        // Host bypass is a separate code path, so drive it directly.
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> hostInput (2, blockSize);
        fillWithSine (hostInput, 1000.0, sampleRate);
        hostInput.applyGain (0.5f);

        // The bypass fade is 20 ms, longer than one block, so a host that is
        // bypassed keeps calling this; measure the last of a run.
        juce::AudioBuffer<float> hostOutput;
        juce::MidiBuffer midi;

        for (int block = 0; block < 16; ++block)
        {
            hostOutput = hostInput;
            processor.processBlockBypassed (hostOutput, midi);
        }

        check (buffersMatch (hostInput, hostOutput, 1.0e-6f),
               "processBlockBypassed() passes the input through unchanged");
    }

    //==========================================================================
    // State round-trip through the host's save/load hooks.
    {
        setParameterValue (processor, ParamIDs::threshold, -31.5f);
        setParameterValue (processor, ParamIDs::ratio, 6.5f);
        setParameterValue (processor, ParamIDs::release, 420.0f);
        setParameterValue (processor, ParamIDs::mix, 42.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        check (state.getSize() > 0, "getStateInformation() produces data");

        MyFirstBusCompressorAudioProcessor restored;
        restored.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        restored.prepareToPlay (sampleRate, blockSize);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredState = restored.getValueTreeState();

        check (std::abs (restoredState.getRawParameterValue (ParamIDs::threshold)->load() + 31.5f) < 1.0e-3f,
               "state restores the threshold");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::ratio)->load() - 6.5f) < 1.0e-3f,
               "state restores the ratio");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::release)->load() - 420.0f) < 0.5f,
               "state restores the release");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::mix)->load() - 42.0f) < 1.0e-3f,
               "state restores the mix");

        const char garbage[] = "this is not a plugin state";
        restored.setStateInformation (garbage, (int) sizeof (garbage));
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::ratio)->load() - 6.5f) < 1.0e-3f,
               "garbage state is ignored");
    }

    //==========================================================================
    // Factory presets.
    {
        check (processor.getNumPrograms() >= 3, "factory presets are published");

        bool namesAreFilled = true;

        for (int program = 0; program < processor.getNumPrograms(); ++program)
            namesAreFilled = namesAreFilled && processor.getProgramName (program).isNotEmpty();

        check (namesAreFilled, "every preset has a name");
        check (processor.getProgramName (processor.getNumPrograms()).isEmpty(),
               "an out-of-range preset name is empty");

        processor.setCurrentProgram (1);
        check (processor.getCurrentProgram() == 1, "setCurrentProgram() selects the program");

        const auto thresholdAtPresetOne = processor.getValueTreeState()
                                              .getRawParameterValue (ParamIDs::threshold)->load();
        processor.setCurrentProgram (2);
        check (std::abs (processor.getValueTreeState()
                             .getRawParameterValue (ParamIDs::threshold)->load()
                         - thresholdAtPresetOne) > 0.1f,
               "presets change the parameters");

        processor.setCurrentProgram (processor.getNumPrograms());
        check (processor.getCurrentProgram() == 2, "an out-of-range program is ignored");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstBusCompressorAudioProcessor editorProcessor;
        editorProcessor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        editorProcessor.prepareToPlay (sampleRate, blockSize);

        std::unique_ptr<MyFirstBusCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstBusCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 420);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* ratioSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("ratioSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && ratioSlider != nullptr && mixSlider != nullptr,
                   "the threshold, ratio and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 420,
                   "560x420 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && ratioSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.0f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 6.5f);

                check (std::abs (thresholdSlider->getValue() + 27.0) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (ratioSlider->getValue() - 6.5) < 0.01,
                       "the ratio parameter reaches its knob");

                check (! ratioSlider->getBounds().intersects (thresholdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");

                editor->setSize (1000, 700);
                check (ratioSlider->getBounds().getHeight() > 0,
                       "the layout survives the largest size");
            }

            editor.reset();
            editorProcessor.releaseResources();
        }
    }

    processor.releaseResources();

    return waives::test::report();
}
