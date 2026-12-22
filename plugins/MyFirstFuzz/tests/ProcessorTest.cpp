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

    void setParameterValue (MyFirstFuzzAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstFuzzAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFuzzAudioProcessor& processor,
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

    bool buffersMatchFrom (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int start,
                           float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = start; i < a.getNumSamples(); ++i)
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i])
                    || std::abs (left[i] - right[i]) > tolerance)
                    return false;
        }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (samples[i]));
        }

        return peak;
    }

    double rmsOf (const juce::AudioBuffer<float>& buffer, int channel, int start)
    {
        const auto* samples = buffer.getReadPointer (channel);
        const auto count = buffer.getNumSamples() - start;

        if (count <= 0)
            return 0.0;

        auto sum = 0.0;

        for (int i = start; i < buffer.getNumSamples(); ++i)
            sum += (double) samples[i] * (double) samples[i];

        return std::sqrt (sum / (double) count);
    }

    // Magnitude of one bin without an FFT: the harmonics of a steady sine are all
    // this test needs, and Goertzel keeps the test free of a juce::dsp::FFT.
    double goertzelMagnitude (const juce::AudioBuffer<float>& buffer, int channel,
                              int start, int length, double frequency)
    {
        const auto coefficient = 2.0 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                 * frequency / sampleRate);
        const auto* samples = buffer.getReadPointer (channel);

        auto previous = 0.0;
        auto previousPrevious = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto current = (double) samples[start + i]
                                 + coefficient * previous - previousPrevious;
            previousPrevious = previous;
            previous = current;
        }

        const auto power = previous * previous + previousPrevious * previousPrevious
                           - coefficient * previous * previousPrevious;

        return 2.0 * std::sqrt (juce::jmax (0.0, power)) / (double) length;
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % returns the input bit for bit.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.3f);
        const auto original = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, original), "mix 0 % passes the dry signal through untouched");
        processor.releaseResources();
    }

    //==========================================================================
    // The bypass parameter and the host's bypass both return the input. The
    // bypass ramp is 20 ms, so the comparison starts after the first block.
    {
        MyFirstFuzzAudioProcessor parameterBypass;
        setParameterValue (parameterBypass, ParamIDs::bypass, 1.0f);
        prepare (parameterBypass);

        auto buffer = makeSine (1000.0, 0.25, 0.3f);
        const auto original = buffer;
        processAll (parameterBypass, buffer);
        check (buffersMatch (buffer, original), "the bypass parameter passes the dry signal through");
        parameterBypass.releaseResources();

        MyFirstFuzzAudioProcessor hostBypass;
        prepare (hostBypass);

        auto hostBuffer = makeSine (1000.0, 0.25, 0.3f);
        processAll (hostBypass, hostBuffer, true);
        check (buffersMatchFrom (hostBuffer, original, 4 * blockSize),
               "processBlockBypassed() settles back to the dry signal");
        hostBypass.releaseResources();
    }

    //==========================================================================
    // Silence in, silence out: no bias source, no noise.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 40.0f);
        prepare (processor);

        juce::AudioBuffer<float> silent (2, 4800);
        silent.clear();
        processAll (processor, silent);

        check (peakMagnitude (silent) < 1.0e-9f, "silence stays silent at full drive");
        processor.releaseResources();
    }

    //==========================================================================
    // Drive 0 dB with a quiet signal stays below the rails, so the pedal is
    // transparent there: that is what makes Drive the only gain stage.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.02f);
        const auto inputRms = rmsOf (buffer, 0, 0);
        processAll (processor, buffer);
        const auto outputRms = rmsOf (buffer, 0, 4800);

        check (std::abs (outputRms - inputRms) < inputRms * 0.05,
               "drive 0 dB and a quiet input are near unity gain");
        processor.releaseResources();
    }

    //==========================================================================
    // Hard drive clips both halves and adds harmonics. The third harmonic has to
    // be well above the noise floor of a clipped sine (~0.33 of the fundamental
    // for a square wave).
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.3f);
        processAll (processor, buffer);

        const auto fundamental = goertzelMagnitude (buffer, 0, 4800, 9600, 1000.0);
        const auto third       = goertzelMagnitude (buffer, 0, 4800, 9600, 3000.0);
        const auto fifth       = goertzelMagnitude (buffer, 0, 4800, 9600, 5000.0);

        check (fundamental > 0.1, "the driven signal still has a fundamental");
        check (third / fundamental > 0.1, "24 dB of drive generates a strong third harmonic");
        check (fifth / fundamental > 0.02, "24 dB of drive generates a fifth harmonic too");
        processor.releaseResources();
    }

    //==========================================================================
    // The rails bound the output even for an input far above full scale.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 40.0f);
        setParameterValue (processor, ParamIDs::tone, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 8.0f);
        processAll (processor, buffer);

        // The low-pass rings a little at the clipped edges; the point is that the
        // output is bounded, not that it stops at exactly 1.0.
        check (peakMagnitude (buffer) < 1.2f,
               "an 8.0 input at 40 dB of drive stays bounded by the rails");
        processor.releaseResources();
    }

    //==========================================================================
    // Tone is the low-pass after the clipper: at its minimum an 8 kHz tone is
    // heavily attenuated, at its maximum it is not.
    {
        MyFirstFuzzAudioProcessor dark;
        setParameterValue (dark, ParamIDs::drive, 0.0f);
        setParameterValue (dark, ParamIDs::tone, 0.0f);
        prepare (dark);

        auto darkBuffer = makeSine (8000.0, 0.25, 0.05f);
        processAll (dark, darkBuffer);
        const auto darkRms = rmsOf (darkBuffer, 0, 4800);
        dark.releaseResources();

        MyFirstFuzzAudioProcessor bright;
        setParameterValue (bright, ParamIDs::drive, 0.0f);
        setParameterValue (bright, ParamIDs::tone, 100.0f);
        prepare (bright);

        auto brightBuffer = makeSine (8000.0, 0.25, 0.05f);
        processAll (bright, brightBuffer);
        const auto brightRms = rmsOf (brightBuffer, 0, 4800);
        bright.releaseResources();

        check (brightRms > darkRms * 5.0, "tone at 0 % rolls 8 kHz off hard");
    }

    //==========================================================================
    // Level trims the fuzz, and the channels stay independent.
    {
        MyFirstFuzzAudioProcessor unity;
        setParameterValue (unity, ParamIDs::drive, 18.0f);
        setParameterValue (unity, ParamIDs::level, 0.0f);
        prepare (unity);

        auto unityBuffer = makeSine (1000.0, 0.25, 0.3f);
        processAll (unity, unityBuffer);
        const auto unityRms = rmsOf (unityBuffer, 0, 4800);
        unity.releaseResources();

        MyFirstFuzzAudioProcessor trimmed;
        setParameterValue (trimmed, ParamIDs::drive, 18.0f);
        setParameterValue (trimmed, ParamIDs::level, -12.0f);
        prepare (trimmed);

        auto trimmedBuffer = makeSine (1000.0, 0.25, 0.3f);
        processAll (trimmed, trimmedBuffer);
        const auto trimmedRms = rmsOf (trimmedBuffer, 0, 4800);
        trimmed.releaseResources();

        const auto ratio = trimmedRms / unityRms;
        check (ratio > 0.22 && ratio < 0.28, "level -12 dB scales the output by a quarter");
    }

    //==========================================================================
    // A silent right channel must stay silent while the left is driven hard:
    // clipping is per channel, not linked.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 30.0f);
        prepare (processor);

        juce::AudioBuffer<float> leftOnly (2, 9600);
        leftOnly.clear();
        fillWithSine (leftOnly, 1000.0, sampleRate);   // both channels, then keep left only
        leftOnly.clear (1, 0, leftOnly.getNumSamples());

        processAll (processor, leftOnly);

        check (peakMagnitude (leftOnly) > 0.1f, "the driven channel is audible");
        check (leftOnly.getMagnitude (1, 0, leftOnly.getNumSamples()) < 1.0e-9f,
               "a silent channel stays silent next to a clipped one");
        processor.releaseResources();
    }

    //==========================================================================
    // Mono processing.
    {
        MyFirstFuzzAudioProcessor processor;
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 9600);
        buffer.clear();
        auto* samples = buffer.getWritePointer (0);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            samples[i] = 0.3f * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0
                                          * (double) i / sampleRate);

        processAll (processor, buffer);

        const auto rms = rmsOf (buffer, 0, 4800);
        check (std::isfinite (rms) && rms > 0.1, "mono input is processed");
        processor.releaseResources();
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstFuzzAudioProcessor source;
        setParameterValue (source, ParamIDs::drive, 30.0f);
        setParameterValue (source, ParamIDs::tone, 25.0f);
        setParameterValue (source, ParamIDs::level, -6.0f);
        setParameterValue (source, ParamIDs::mix, 70.0f);
        prepare (source);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstFuzzAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* drive = restored.getValueTreeState().getParameter (ParamIDs::drive);
        auto* tone  = restored.getValueTreeState().getParameter (ParamIDs::tone);
        auto* level = restored.getValueTreeState().getParameter (ParamIDs::level);
        auto* mix   = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (drive->convertFrom0to1 (drive->getValue()) - 30.0f) < 0.1f,
               "the drive survives a state round-trip");
        check (std::abs (tone->convertFrom0to1 (tone->getValue()) - 25.0f) < 0.1f,
               "the tone survives a state round-trip");
        check (std::abs (level->convertFrom0to1 (level->getValue()) + 6.0f) < 0.1f,
               "the level survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 70.0f) < 0.1f,
               "the mix survives a state round-trip");

        source.releaseResources();
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstFuzzAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstFuzzAudioProcessorEditor> editor (
            static_cast<MyFirstFuzzAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 300);

            auto* driveSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("driveSlider"));
            auto* toneSlider  = dynamic_cast<juce::Slider*> (editor->findChildWithID ("toneSlider"));
            auto* levelSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("levelSlider"));
            auto* mixSlider   = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (driveSlider != nullptr && toneSlider != nullptr
                       && levelSlider != nullptr && mixSlider != nullptr,
                   "the drive, tone, level and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 300,
                   "560x300 is the smallest size the layout allows");

            if (driveSlider != nullptr && toneSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::drive, 30.0f);
                setParameterValue (editorProcessor, ParamIDs::tone, 40.0f);

                check (std::abs (driveSlider->getValue() - 30.0) < 0.01,
                       "the drive parameter reaches its knob");
                check (std::abs (toneSlider->getValue() - 40.0) < 0.01,
                       "the tone parameter reaches its knob");

                check (! driveSlider->getBounds().intersects (toneSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
