// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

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

    // Settings where nothing should touch the signal, so a test can switch on
    // exactly the one thing it is about.
    void makeNeutral (MyFirstBusCompressorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::bypass,    0.0f);
        setParameterValue (processor, ParamIDs::mix,       100.0f);
        setParameterValue (processor, ParamIDs::makeup,    0.0f);
        setParameterValue (processor, ParamIDs::knee,      0.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        setParameterValue (processor, ParamIDs::attack,    0.5f);
        setParameterValue (processor, ParamIDs::release,   100.0f);
    }

    void prepare (MyFirstBusCompressorAudioProcessor& processor, int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstBusCompressorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int chunkSize = blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       int numChannels = 2, float amplitude = 0.5f)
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / length), -120.0);
    }

    // Steady-state RMS of the last half second, so the attack ramp is over.
    double steadyRmsDb (const juce::AudioBuffer<float>& buffer)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, 0, start, buffer.getNumSamples() - start);
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    // Renders `seconds` of a 1 kHz sine and returns the processed buffer.
    juce::AudioBuffer<float> render (MyFirstBusCompressorAudioProcessor& processor,
                                     double seconds = 1.0, double frequency = 1000.0,
                                     float amplitude = 0.5f, int numChannels = 2)
    {
        auto buffer = makeSine (frequency, seconds, numChannels, amplitude);
        processAll (processor, buffer);
        return buffer;
    }
}

//==============================================================================
int main()
{
    MyFirstBusCompressorAudioProcessor processor;

    //==========================================================================
    // Silence stays silent, and the plugin does not invent samples.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();
        processAll (processor, buffer);

        check (! (buffer.getMagnitude (0, 0, buffer.getNumSamples()) > 0.0f),
               "silence in stays silence out");
        check (allFinite (buffer), "silence produces no NaN or infinity");
    }

    //==========================================================================
    // Below the threshold the plugin must be a clean pass-through, not merely
    // "quiet": a gain of 1.0 and a mix of 100 % multiply by exactly one.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        prepare (processor);

        // Peak of -50 dBFS is 20 dB under the threshold.
        auto input = makeSine (1000.0, 1.0, 2, 0.00316f);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 0.0f),
               "a signal below the threshold comes back bit-exact");
        check (! (processor.getGainReductionDb() > 0.0f),
               "the meter reads no gain reduction below the threshold");
    }

    //==========================================================================
    // How much it compresses: 18 dB over a 4:1 threshold should leave 4.5 dB
    // over the threshold, i.e. 13.5 dB of reduction.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        const auto buffer = render (processor, 1.0);
        const auto level = steadyRmsDb (buffer);

        // A 0.5 sine peaks at -6 dBFS and has an RMS of -9 dBFS; 13.5 dB of
        // reduction puts it at about -22.5 dBFS.
        check (std::abs (level - (-22.5)) < 2.0,
               "4:1 over 18 dB compresses by about 13.5 dB");
        check (processor.getGainReductionDb() > 10.0f,
               "the meter reports the gain reduction");
    }

    //==========================================================================
    // A higher ratio has to reduce more, and the knee has to make the first
    // decibels above the threshold gentler than the ratio alone.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        prepare (processor);
        const auto gentle = steadyRmsDb (render (processor, 1.0));

        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        prepare (processor);
        const auto firm = steadyRmsDb (render (processor, 1.0));

        check (firm < gentle - 4.0, "8:1 compresses more than 2:1");

        // At the threshold a hard knee has not started, while a 24 dB knee is
        // already a quarter of the way into its curve: that is the smooth
        // transition the knee is for.
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -12.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor);
        const auto hardKnee = steadyRmsDb (render (processor, 1.0, 1000.0, 0.25f));

        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -12.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::knee, 24.0f);
        prepare (processor);
        const auto softKnee = steadyRmsDb (render (processor, 1.0, 1000.0, 0.25f));

        check (softKnee < hardKnee - 2.0,
               "a soft knee starts compressing at the threshold");
        check (processor.getGainReductionDb() > 0.5f,
               "the soft knee's gentle reduction shows on the meter");
    }

    //==========================================================================
    // Makeup gain is a plain trim after the compressor.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);
        const auto flat = steadyRmsDb (render (processor, 1.0));

        setParameterValue (processor, ParamIDs::makeup, 6.0f);
        const auto lifted = steadyRmsDb (render (processor, 1.0));

        check (std::abs ((lifted - flat) - 6.0) < 0.5,
               "makeup gain adds exactly the trim it says");
    }

    //==========================================================================
    // Attack and release: a fast attack grabs a short burst, a slow one barely
    // starts; the release lets go after the signal stops.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        prepare (processor);
        render (processor, 0.05);
        const auto fastAttack = processor.getGainReductionDb();

        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::attack, 200.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        prepare (processor);
        render (processor, 0.05);
        const auto slowAttack = processor.getGainReductionDb();

        check (fastAttack > slowAttack + 5.0f,
               "a slow attack reaches less gain reduction in the same 50 ms");

        // 1 s of silence is ten release time constants.
        juce::AudioBuffer<float> silence (2, (int) sampleRate);
        silence.clear();
        processAll (processor, silence);

        check (processor.getGainReductionDb() < 0.5f,
               "the release returns to no gain reduction after the signal stops");
    }

    //==========================================================================
    // Sidechain high-pass: 50 Hz at the same level should stop triggering the
    // detector once the filter is above it.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        prepare (processor);
        render (processor, 0.5, 50.0);
        const auto lowSidechain = processor.getGainReductionDb();

        setParameterValue (processor, ParamIDs::sidechain, 500.0f);
        prepare (processor);
        render (processor, 0.5, 50.0);
        const auto highSidechain = processor.getGainReductionDb();

        check (lowSidechain > highSidechain + 5.0f,
               "the sidechain high-pass keeps bass out of the detector");

        // The filter is on the detector only: with the bass out of the way the
        // audio itself is untouched.
        auto bass = makeSine (50.0, 0.5, 2, 0.5f);
        auto bassOut = bass;
        processAll (processor, bassOut);
        const auto gainDb = rmsDb (bassOut, 0, 0, bassOut.getNumSamples())
                            - rmsDb (bass, 0, 0, bass.getNumSamples());

        check (std::abs (gainDb) < 1.0, "the sidechain filter does not change the audio");
    }

    //==========================================================================
    // Stereo link: a loud left channel has to duck the quiet right channel by
    // the same amount, or the image would move.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -24.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 0.5f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.05f);

        auto processed = buffer;
        processAll (processor, processed);

        const auto start = processed.getNumSamples() / 2;
        const auto length = processed.getNumSamples() - start;
        const auto leftGain  = rmsDb (processed, 0, start, length) - rmsDb (buffer, 0, start, length);
        const auto rightGain = rmsDb (processed, 1, start, length) - rmsDb (buffer, 1, start, length);

        check (std::abs (leftGain - rightGain) < 0.1,
               "both channels get the same gain, so the stereo image holds");
        check (leftGain < -6.0, "the loud channel is actually compressed");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the compressor is working hard.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto input = makeSine (1000.0, 0.5);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 0.0f), "a 0 % mix is the untouched input");
    }

    //==========================================================================
    // Both bypass routes hand back the input, and the host route is its own
    // code path so it gets its own call.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        // Let the 20 ms crossfade to dry finish before comparing.
        juce::AudioBuffer<float> warmUp (2, (int) (sampleRate * 0.1));
        fillWithSine (warmUp, 1000.0, sampleRate);
        processAll (processor, warmUp);

        auto input = makeSine (1000.0, 0.5);
        auto output = input;
        processAll (processor, output);
        check (buffersMatch (input, output, 0.0f), "the bypass parameter returns the input");

        // The parameter has to be off here, or the parameter route would pass
        // the check even if processBlockBypassed() did nothing.
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto hostInput = makeSine (1000.0, 0.5);
        auto hostOutput = hostInput;
        juce::MidiBuffer midi;

        for (int start = 0; start < hostOutput.getNumSamples(); start += blockSize)
        {
            juce::AudioBuffer<float> view (hostOutput.getArrayOfWritePointers(),
                                           hostOutput.getNumChannels(), start,
                                           juce::jmin (blockSize, hostOutput.getNumSamples() - start));
            processor.processBlockBypassed (view, midi);
        }

        check (buffersMatch (hostInput, hostOutput, 0.0f),
               "processBlockBypassed() returns the input");
    }

    //==========================================================================
    // A knob jump inside a long block ramps instead of stepping, and extreme
    // settings stay finite.
    {
        makeNeutral (processor);
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::release, 10.0f);
        prepare (processor);

        // Prime the detector.
        render (processor, 0.2);

        setParameterValue (processor, ParamIDs::makeup, 24.0f);

        juce::AudioBuffer<float> block (1, 4096);
        fillWithSine (block, 1000.0, sampleRate);
        block.applyGain (0.9f);
        processAll (processor, block, 4096);

        check (allFinite (block), "extreme settings stay finite");

        const auto early = rmsDb (block, 0, 0, 64);
        const auto late  = rmsDb (block, 0, 4096 - 480, 480);

        check (late > early + 3.0, "a 24 dB makeup jump is ramped, not applied instantly");
    }

    //==========================================================================
    // State round-trip through the host's save/load hooks.
    {
        setParameterValue (processor, ParamIDs::threshold, -21.5f);
        setParameterValue (processor, ParamIDs::ratio, 6.5f);
        setParameterValue (processor, ParamIDs::release, 321.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        check (state.getSize() > 0, "getStateInformation() produces data");

        MyFirstBusCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredState = restored.getValueTreeState();

        check (std::abs (restoredState.getRawParameterValue (ParamIDs::threshold)->load() + 21.5f) < 1.0e-3f,
               "state restores the threshold");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::ratio)->load() - 6.5f) < 1.0e-3f,
               "state restores the ratio");
        check (std::abs (restoredState.getRawParameterValue (ParamIDs::release)->load() - 321.0f) < 1.0f,
               "state restores the release");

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

        const auto ratioAtPresetOne =
            processor.getValueTreeState().getRawParameterValue (ParamIDs::ratio)->load();
        processor.setCurrentProgram (2);
        check (std::abs (processor.getValueTreeState().getRawParameterValue (ParamIDs::ratio)->load()
                        - ratioAtPresetOne) > 0.1f,
               "presets change the parameters");

        processor.setCurrentProgram (processor.getNumPrograms());
        check (processor.getCurrentProgram() == 2, "an out-of-range program is ignored");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstBusCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstBusCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstBusCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 400);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* ratioSlider     = dynamic_cast<juce::Slider*> (editor->findChildWithID ("ratioSlider"));
            auto* mixSlider       = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && ratioSlider != nullptr && mixSlider != nullptr,
                   "the threshold, ratio and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 400,
                   "560x400 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && ratioSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -33.5f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 12.5f);

                check (std::abs (thresholdSlider->getValue() + 33.5) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (ratioSlider->getValue() - 12.5) < 0.01,
                       "the ratio parameter reaches its knob");

                check (! ratioSlider->getBounds().intersects (thresholdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");

                editor->setSize (1000, 720);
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
