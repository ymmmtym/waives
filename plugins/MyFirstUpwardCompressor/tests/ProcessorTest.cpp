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

    void setParameterValue (MyFirstUpwardCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstUpwardCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstUpwardCompressorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeConstant (float value, double seconds, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));

        for (int channel = 0; channel < channels; ++channel)
            buffer.clear (channel, 0, buffer.getNumSamples());

        for (int channel = 0; channel < channels; ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), value,
                                               buffer.getNumSamples());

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

    double lastQuarterRms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto length = buffer.getNumSamples() / 4;
        return rms (buffer, channel, buffer.getNumSamples() - length, length);
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // Ratio 1:1, no trim and full mix must be a bit-exact pass-through.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 0.5);
        buffer.setSample (0, 10, 0.4f);
        buffer.setSample (1, 20, -0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-9f),
               "ratio 1:1 passes the signal through unchanged");
    }

    //==========================================================================
    // A steady -40 dBFS signal with a -20 dB threshold at 2:1 must rise by
    // exactly half the distance to the threshold, i.e. +10 dB.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::attack, 2.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 1.0);
        processAll (processor, buffer);

        const auto measured = lastQuarterRms (buffer, 0);
        const auto expected = 0.01 * std::pow (10.0, 10.0 / 20.0);

        check (std::abs (measured / expected - 1.0) < 0.005,
               "a -40 dBFS signal at 2:1 rises by 10 dB");
        check (std::abs (processor.getCurrentGainDb() - 10.0f) < 0.1f,
               "the gain readout reports the applied lift");
    }

    //==========================================================================
    // Material above the threshold is not touched at all.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto buffer = makeConstant (0.5f, 0.5);
        processAll (processor, buffer);

        // The first few milliseconds are still lifted while the detector
        // settles, so compare the steady state.
        check (std::abs (tailRms (buffer, 0) / 0.5 - 1.0) < 1.0e-4,
               "a sustained signal above the threshold is left alone");
    }

    //==========================================================================
    // A higher ratio lifts more: 4:1 at -40 dBFS is +15 dB.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 2.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 1.0);
        processAll (processor, buffer);

        const auto measured = lastQuarterRms (buffer, 0);
        const auto expected = 0.01 * std::pow (10.0, 15.0 / 20.0);

        check (std::abs (measured / expected - 1.0) < 0.005,
               "4:1 lifts a -40 dBFS signal by 15 dB");
    }

    //==========================================================================
    // Attack: a loud passage arriving while the lift is active must be allowed
    // through at first and then settle back to unity.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::attack, 100.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        prepare (processor);

        auto quiet = makeConstant (0.01f, 0.5);
        processAll (processor, quiet);

        auto loud = makeConstant (0.5f, 0.5);
        processAll (processor, loud);

        check (loud.getSample (0, 0) > 1.0f,
               "the attack lets the first loud sample through with the lift still applied");
        check (std::abs (loud.getSample (0, loud.getNumSamples() - 1) - 0.5f) < 0.01f,
               "the attack settles back to unity on sustained loud material");
    }

    //==========================================================================
    // One detector for both channels: a loud left channel must stop the quiet
    // right channel from being lifted.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::attack, 2.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 0.5);
        juce::FloatVectorOperations::fill (buffer.getWritePointer (0), 0.5f,
                                           buffer.getNumSamples());

        processAll (processor, buffer);

        check (std::abs (buffer.getSample (1, buffer.getNumSamples() - 1) - 0.01f) < 1.0e-6f,
               "the stereo detector links both channels");
    }

    //==========================================================================
    // Output trim applies to the wet path only.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeConstant (0.5f, 0.5);
        processAll (processor, buffer);

        const auto ratio = tailRms (buffer, 0) / 0.5;

        check (std::abs (ratio - juce::Decibels::decibelsToGain (-6.0f)) < 0.001,
               "output -6 dB halves the signal");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-9f), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-9f),
               "the bypass parameter returns the dry signal");
    }

    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto warmup = makeConstant (0.01f, 0.5);
        processAll (processor, warmup);

        auto buffer = makeConstant (0.01f, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (rms (buffer, 0, start, length) - rms (reference, 0, start, length))
                   < 1.0e-4,
               "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Mono is processed with the same detector.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::attack, 2.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor, 1);

        auto buffer = makeConstant (0.01f, 1.0, 1);
        processAll (processor, buffer);

        const auto expected = 0.01 * std::pow (10.0, 10.0 / 20.0);

        check (std::abs (lastQuarterRms (buffer, 0) / expected - 1.0) < 0.005,
               "mono input gets the same 10 dB lift");
    }

    //==========================================================================
    // Silence must not blow up or produce NaN.
    {
        MyFirstUpwardCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        prepare (processor);

        auto buffer = makeConstant (0.0f, 0.5);
        processAll (processor, buffer);

        check (isFinite (buffer), "silence produces no NaN or infinity");
        check (tailRms (buffer, 0) < 1.0e-9, "silence stays silent");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstUpwardCompressorAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::threshold, { -60.0f, -30.0f, -0.1f, 0.0f } },
            { ParamIDs::ratio,     { 1.0f, 2.0f, 9.9f, 10.0f } },
            { ParamIDs::attack,    { 1.0f, 20.0f, 199.9f, 200.0f } },
            { ParamIDs::release,   { 20.0f, 200.0f, 999.0f, 1000.0f } },
            { ParamIDs::output,    { -24.0f, 0.0f, 6.0f, 24.0f } },
            { ParamIDs::mix,       { 0.0f, 100.0f } },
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
        MyFirstUpwardCompressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::threshold, -45.0f);
        setParameterValue (processor, ParamIDs::ratio, 3.5f);
        setParameterValue (processor, ParamIDs::attack, 35.0f);
        setParameterValue (processor, ParamIDs::release, 350.0f);
        setParameterValue (processor, ParamIDs::output, -3.5f);
        setParameterValue (processor, ParamIDs::mix, 60.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstUpwardCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        struct Case { const char* id; float expected; const char* what; };

        const Case cases[] = {
            { ParamIDs::threshold, -45.0f, "the threshold survives a state round-trip" },
            { ParamIDs::ratio,       3.5f, "the ratio survives a state round-trip" },
            { ParamIDs::attack,     35.0f, "the attack survives a state round-trip" },
            { ParamIDs::release,   350.0f, "the release survives a state round-trip" },
            { ParamIDs::output,     -3.5f, "the output trim survives a state round-trip" },
            { ParamIDs::mix,        60.0f, "the mix survives a state round-trip" },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = restored.getValueTreeState().getParameter (testCase.id);

            check (std::abs (parameter->convertFrom0to1 (parameter->getValue())
                             - testCase.expected) < 0.1f,
                   testCase.what);
        }
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstUpwardCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstUpwardCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstUpwardCompressorAudioProcessorEditor*> (
                editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 340);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("thresholdSlider"));
            auto* ratioSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("ratioSlider"));
            auto* attackSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("attackSlider"));
            auto* releaseSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("releaseSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (
                editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && ratioSlider != nullptr
                       && attackSlider != nullptr && releaseSlider != nullptr
                       && mixSlider != nullptr,
                   "the threshold, ratio, attack, release and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 340,
                   "640x340 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && ratioSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -45.0f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 5.0f);

                check (std::abs (thresholdSlider->getValue() + 45.0) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (ratioSlider->getValue() - 5.0) < 0.01,
                       "the ratio parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (ratioSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
