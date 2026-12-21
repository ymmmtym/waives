// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultibandExpanderAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandExpanderAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandExpanderAudioProcessor& processor,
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
    // Ratio 1:1 with full mix must be a bit-exact pass-through: the three
    // crossover bands sum back to the input, so unity gain cancels exactly.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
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
    // A steady -40 dBFS low band with a -20 dB threshold at 2:1 must drop by
    // exactly 20 dB. Constant input keeps the test inside the low band.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::range, 40.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 1.0);
        processAll (processor, buffer);

        const auto measured = lastQuarterRms (buffer, 0);
        const auto expected = 0.01 * std::pow (10.0, -20.0 / 20.0);

        check (std::abs (measured / expected - 1.0) < 0.005,
               "a -40 dBFS band at 2:1 drops by 20 dB");
        check (std::abs (processor.getBandGainDb (0) + 20.0f) < 0.1f,
               "the low band gain readout reports the reduction");
    }

    //==========================================================================
    // Material above the threshold is not touched.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto buffer = makeConstant (0.5f, 0.5);
        processAll (processor, buffer);

        check (std::abs (tailRms (buffer, 0) / 0.5 - 1.0) < 1.0e-4,
               "a sustained signal above the threshold is left alone");
    }

    //==========================================================================
    // A higher ratio pushes further down: 4:1 at -40 dBFS is -60 dB.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::range, 60.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 1.0);
        processAll (processor, buffer);

        const auto measured = lastQuarterRms (buffer, 0);
        const auto expected = 0.01 * std::pow (10.0, -60.0 / 20.0);

        check (std::abs (measured / expected - 1.0) < 0.01,
               "4:1 pushes a -40 dBFS band down by 60 dB");
    }

    //==========================================================================
    // The range parameter caps the attenuation.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::range, 20.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 1.0);
        processAll (processor, buffer);

        const auto measured = lastQuarterRms (buffer, 0);
        const auto expected = 0.01 * std::pow (10.0, -20.0 / 20.0);

        check (std::abs (measured / expected - 1.0) < 0.005,
               "the range parameter stops the gain at -20 dB");
    }

    //==========================================================================
    // One detector per band links the channels: a loud left channel must stop
    // the quiet right channel from being expanded.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::range, 60.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        prepare (processor);

        auto buffer = makeConstant (0.01f, 0.5);
        juce::FloatVectorOperations::fill (buffer.getWritePointer (0), 0.5f,
                                           buffer.getNumSamples());

        processAll (processor, buffer);

        check (std::abs (buffer.getSample (1, buffer.getNumSamples() - 1) - 0.01f) < 1.0e-6f,
               "the stereo detector links both channels per band");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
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
        MyFirstMultibandExpanderAudioProcessor processor;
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
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::range, 60.0f);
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
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        prepare (processor, 1);

        auto buffer = makeConstant (0.01f, 1.0, 1);
        processAll (processor, buffer);

        const auto expected = 0.01 * std::pow (10.0, -20.0 / 20.0);

        check (std::abs (lastQuarterRms (buffer, 0) / expected - 1.0) < 0.005,
               "mono input gets the same 20 dB reduction");
    }

    //==========================================================================
    // Silence must not blow up or produce NaN.
    {
        MyFirstMultibandExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::range, 60.0f);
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
        MyFirstMultibandExpanderAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::lowCrossover,  { 20.0f, 200.0f, 999.0f, 1000.0f } },
            { ParamIDs::highCrossover, { 500.0f, 4000.0f, 19999.0f, 20000.0f } },
            { ParamIDs::threshold,     { -80.0f, -40.0f, -0.1f, 0.0f } },
            { ParamIDs::ratio,         { 1.0f, 2.0f, 9.9f, 10.0f } },
            { ParamIDs::range,         { 0.0f, 40.0f, 60.0f } },
            { ParamIDs::attack,        { 1.0f, 10.0f, 200.0f } },
            { ParamIDs::release,       { 20.0f, 150.0f, 1000.0f } },
            { ParamIDs::mix,           { 0.0f, 50.0f, 100.0f } },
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
        MyFirstMultibandExpanderAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowCrossover, 120.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 6500.0f);
        setParameterValue (processor, ParamIDs::threshold, -35.0f);
        setParameterValue (processor, ParamIDs::ratio, 3.5f);
        setParameterValue (processor, ParamIDs::range, 25.0f);
        setParameterValue (processor, ParamIDs::attack, 25.0f);
        setParameterValue (processor, ParamIDs::release, 350.0f);
        setParameterValue (processor, ParamIDs::mix, 60.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandExpanderAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        struct Case { const char* id; float expected; const char* what; };

        const Case cases[] = {
            { ParamIDs::lowCrossover,  120.0f, "the low crossover survives a state round-trip" },
            { ParamIDs::highCrossover, 6500.0f, "the high crossover survives a state round-trip" },
            { ParamIDs::threshold,    -35.0f, "the threshold survives a state round-trip" },
            { ParamIDs::ratio,          3.5f, "the ratio survives a state round-trip" },
            { ParamIDs::range,         25.0f, "the range survives a state round-trip" },
            { ParamIDs::attack,        25.0f, "the attack survives a state round-trip" },
            { ParamIDs::release,      350.0f, "the release survives a state round-trip" },
            { ParamIDs::mix,           60.0f, "the mix survives a state round-trip" },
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
        MyFirstMultibandExpanderAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMultibandExpanderAudioProcessorEditor> editor (
            static_cast<MyFirstMultibandExpanderAudioProcessorEditor*> (
                editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (720, 420);

            const char* sliderIDs[] = {
                "lowCrossoverSlider", "highCrossoverSlider", "thresholdSlider", "ratioSlider",
                "rangeSlider", "attackSlider", "releaseSlider", "mixSlider",
            };

            std::array<juce::Slider*, 8> sliders {};

            for (size_t index = 0; index < sliders.size(); ++index)
            {
                sliders[index] = dynamic_cast<juce::Slider*> (
                    editor->findChildWithID (sliderIDs[index]));

                check (sliders[index] != nullptr, (juce::String ("the ")
                                                       + sliderIDs[index] + " knob is there")
                                                      .toRawUTF8());
            }

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 720
                       && constrainer->getMinimumHeight() == 420,
                   "720x420 is the smallest size the layout allows");

            setParameterValue (editorProcessor, ParamIDs::lowCrossover, 300.0f);
            setParameterValue (editorProcessor, ParamIDs::ratio, 5.0f);

            check (sliders[0] != nullptr && std::abs (sliders[0]->getValue() - 300.0) < 0.01,
                   "the low crossover parameter reaches its knob");
            check (sliders[3] != nullptr && std::abs (sliders[3]->getValue() - 5.0) < 0.01,
                   "the ratio parameter reaches its knob");

            bool overlaps = false;

            for (size_t a = 0; a < sliders.size(); ++a)
                for (size_t b = a + 1; b < sliders.size(); ++b)
                    if (sliders[a] != nullptr && sliders[b] != nullptr
                        && sliders[a]->getBounds().intersects (sliders[b]->getBounds()))
                        overlaps = true;

            check (! overlaps, "the knobs do not overlap at the minimum size");

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
