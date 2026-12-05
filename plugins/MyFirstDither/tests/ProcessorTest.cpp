// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <array>
#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterIndex (MyFirstDitherAudioProcessor& processor,
                            const char* parameterID,
                            int index)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 ((float) index));
    }

    void prepare (MyFirstDitherAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDitherAudioProcessor& processor,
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
        buffer.applyGain (amplitude);
        return buffer;
    }

    double lsb (int bits)
    {
        return 1.0 / std::pow (2.0, bits - 1);
    }

    /** Every sample must sit on the PCM grid of the given word length. */
    bool onGrid (const juce::AudioBuffer<float>& buffer, int bits, double tolerance = 1.0e-4)
    {
        const auto scale = std::pow (2.0, bits - 1);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = (double) samples[i] * scale;

                if (! std::isfinite (value)
                    || std::abs (value - std::round (value)) > tolerance)
                    return false;
            }
        }

        return true;
    }

    /** Largest absolute difference between the output and the input, in LSBs. */
    double maximumErrorInLsb (const juce::AudioBuffer<float>& output,
                              const juce::AudioBuffer<float>& input,
                              int bits)
    {
        double worst = 0.0;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
            for (int i = 0; i < output.getNumSamples(); ++i)
                worst = juce::jmax (worst,
                                    std::abs ((double) output.getSample (channel, i)
                                              - (double) input.getSample (channel, i)));

        return worst / lsb (bits);
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -200.0);
    }

    /** RMS of the difference between output and input after four cascaded
        one-poles at `cutoffHz`, which is steep enough to show the shaping null
        rather than leaking the boosted high end back in. */
    double lowPassedErrorRms (const juce::AudioBuffer<float>& output,
                              const juce::AudioBuffer<float>& input,
                              int channel,
                              double cutoffHz)
    {
        const auto coefficient = std::exp (-2.0 * juce::MathConstants<double>::pi
                                           * cutoffHz / sampleRate);

        std::array<double, 4> state {};

        double sum = 0.0;
        const auto start = output.getNumSamples() / 2;
        int count = 0;

        for (int i = 0; i < output.getNumSamples(); ++i)
        {
            auto value = (double) output.getSample (channel, i)
                         - (double) input.getSample (channel, i);

            for (auto& pole : state)
            {
                pole = (1.0 - coefficient) * value + coefficient * pole;
                value = pole;
            }

            if (i >= start)
            {
                sum += value * value;
                ++count;
            }
        }

        return std::sqrt (sum / (double) juce::jmax (1, count));
    }
}

int main()
{
    //==========================================================================
    // The bypass parameter and the host bypass must be exact copies: a dither
    // stage that leaks an LSB while bypassed breaks A/B comparisons.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 1);
        setParameterIndex (processor, ParamIDs::bypass, 1);

        auto buffer = makeSine (440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter is a bit-exact copy");
    }

    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 2);

        auto buffer = makeSine (440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "processBlockBypassed is a bit-exact copy");
    }

    //==========================================================================
    // "Off" still truncates to the chosen word length, without adding noise.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 0);
        setParameterIndex (processor, ParamIDs::bypass, 0);

        auto buffer = makeSine (440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (onGrid (buffer, 16), "16-bit output sits on the 16-bit grid");
        check (maximumErrorInLsb (buffer, reference, 16) <= 0.5001,
               "dither off leaves at most half an LSB of rounding error");
        check (! buffersMatch (buffer, reference, 1.0e-7f),
               "dither off is still a truncation, not a bypass");
    }

    //==========================================================================
    // TPDF dither is bounded by 1 LSB plus the half LSB of rounding, and it is
    // what decorrelates a silent input from digital black.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 1);

        auto buffer = makeSine (440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (onGrid (buffer, 16), "dithered output stays on the 16-bit grid");
        check (maximumErrorInLsb (buffer, reference, 16) <= 1.5001,
               "TPDF keeps the error within 1.5 LSB");
    }

    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 1);

        juce::AudioBuffer<float> silence (2, 9600);
        silence.clear();

        processAll (processor, silence);

        const auto peak = silence.getMagnitude (0, silence.getNumSamples());
        const auto rms = juce::Decibels::gainToDecibels (
            silence.getRMSLevel (0, 0, silence.getNumSamples()), -200.0f);

        check (peak > 0.0f && peak <= (float) lsb (16) + 1.0e-9f,
               "dither turns digital black into noise within one LSB");
        // TPDF rounds silence to -1, 0 or +1 LSB with weights 1/8, 3/4, 1/8,
        // so the expected RMS is exactly half an LSB (about -96.3 dBFS).
        check (rms > -99.0f && rms < -94.0f,
               "the dither noise sits at the 16-bit noise floor");
    }

    //==========================================================================
    // Independent noise per channel: identical dither on both sides would
    // collapse to mono.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 1);

        juce::AudioBuffer<float> silence (2, 4096);
        silence.clear();
        processAll (processor, silence);

        bool differs = false;

        for (int i = 0; i < silence.getNumSamples() && ! differs; ++i)
            differs = std::abs (silence.getSample (0, i) - silence.getSample (1, i)) > 0.0f;

        check (differs, "the two channels receive independent dither");
    }

    //==========================================================================
    // 24 bit is finer than 16 bit, so a signal already on the 16-bit grid is
    // reproduced exactly.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 2);
        setParameterIndex (processor, ParamIDs::mode, 0);

        auto buffer = makeSine (440.0, 0.1);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = (float) (std::round ((double) samples[i] * 32768.0) / 32768.0);
        }

        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-7f),
               "a 16-bit signal passes a 24-bit quantiser unchanged");
    }

    //==========================================================================
    // Shaping moves the quantisation error out of the midrange. The error is
    // measured after a 1 kHz low-pass, where the second-difference shaping has
    // its deepest null.
    {
        MyFirstDitherAudioProcessor flat;
        MyFirstDitherAudioProcessor shaped;

        prepare (flat);
        prepare (shaped);

        for (auto* processor : { &flat, &shaped })
        {
            setParameterIndex (*processor, ParamIDs::bitDepth, 0);
            setParameterIndex (*processor, ParamIDs::bypass, 0);
        }

        setParameterIndex (flat, ParamIDs::mode, 1);
        setParameterIndex (shaped, ParamIDs::mode, 2);

        auto flatBuffer = makeSine (1000.0, 0.5, 0.5f);
        auto shapedBuffer = flatBuffer;
        const auto reference = flatBuffer;

        processAll (flat, flatBuffer);
        processAll (shaped, shapedBuffer);

        const auto flatError = lowPassedErrorRms (flatBuffer, reference, 0, 1000.0);
        const auto shapedError = lowPassedErrorRms (shapedBuffer, reference, 0, 1000.0);

        const auto improvementDb = 20.0 * std::log10 (flatError / juce::jmax (1.0e-30, shapedError));

        const auto flatFullBand = lowPassedErrorRms (flatBuffer, reference, 0, 24000.0);
        const auto shapedFullBand = lowPassedErrorRms (shapedBuffer, reference, 0, 24000.0);

        check (onGrid (shapedBuffer, 16), "shaped output stays on the 16-bit grid");
        check (improvementDb > 6.0,
               "noise shaping lowers the low-frequency error by more than 6 dB");
        check (shapedFullBand > flatFullBand,
               "the shaping moves the error up rather than removing it");
    }

    //==========================================================================
    // Dither must not change the level of the material.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 1);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.05, "TPDF dither does not change the level");
    }

    //==========================================================================
    // Full scale is the top of the PCM ladder, not +1.0.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 2);

        auto buffer = makeSine (440.0, 0.2, 1.0f);

        processAll (processor, buffer);

        const auto limit = (float) (32767.0 / 32768.0);

        float maximum = -2.0f;
        float minimum = 2.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                maximum = juce::jmax (maximum, samples[i]);
                minimum = juce::jmin (minimum, samples[i]);
            }
        }

        check (maximum <= limit + 1.0e-7f, "full-scale input never exceeds the 16-bit maximum");
        check (minimum >= -1.0f - 1.0e-7f, "the negative rail stops at -1.0, not below");
        check (maximum > 0.99f, "full-scale input still reaches close to full scale");
        check (onGrid (buffer, 16), "a full-scale signal stays on the grid");
    }

    //==========================================================================
    // Word length selection reaches the DSP.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 1);
        setParameterIndex (processor, ParamIDs::mode, 0);

        auto buffer = makeSine (440.0, 0.1);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (onGrid (buffer, 20), "20-bit output sits on the 20-bit grid");
        check (maximumErrorInLsb (buffer, reference, 20) <= 0.5001,
               "20-bit rounding stays within half an LSB");

        check (processor.getBitDepth() == 20, "the processor reports the selected depth");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDitherAudioProcessor processor;

        for (const auto* id : { ParamIDs::bitDepth, ParamIDs::mode })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);
            const auto numSteps = (int) parameter->getNumSteps();

            for (int index = 0; index < numSteps; ++index)
            {
                const auto normalised = parameter->convertTo0to1 ((float) index);
                const auto first = parameter->getText (normalised, 32);
                const auto back = parameter->getValueForText (first);
                const auto second = parameter->getText (back, 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDitherAudioProcessor processor;
        prepare (processor);

        setParameterIndex (processor, ParamIDs::bitDepth, 0);
        setParameterIndex (processor, ParamIDs::mode, 2);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDitherAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (restored.getBitDepth() == 16, "the bit depth survives a state round-trip");

        auto* mode = restored.getValueTreeState().getParameter (ParamIDs::mode);
        check (std::abs (mode->convertFrom0to1 (mode->getValue()) - 2.0f) < 0.01f,
               "the dither mode survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the choices exist, show the parameter's items and do
    // not collide with each other.
    {
        MyFirstDitherAudioProcessor editorProcessor;
        prepare (editorProcessor);

        setParameterIndex (editorProcessor, ParamIDs::bitDepth, 0);
        setParameterIndex (editorProcessor, ParamIDs::mode, 2);

        std::unique_ptr<MyFirstDitherAudioProcessorEditor> editor (
            static_cast<MyFirstDitherAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 320);

            auto* depthBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("bitDepthBox"));
            auto* modeBox  = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("modeBox"));
            auto* bypass   = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("bypassButton"));

            check (depthBox != nullptr && modeBox != nullptr && bypass != nullptr,
                   "the depth, mode and bypass controls are there");

            if (depthBox != nullptr && modeBox != nullptr)
            {
                check (depthBox->getNumItems() == 3 && modeBox->getNumItems() == 3,
                       "both choices list three options");
                check (depthBox->getSelectedItemIndex() == 0,
                       "the bit depth box follows its parameter");
                check (modeBox->getSelectedItemIndex() == 2,
                       "the dither box follows its parameter");
                check (! depthBox->getBounds().intersects (modeBox->getBounds()),
                       "the two choices do not overlap");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
