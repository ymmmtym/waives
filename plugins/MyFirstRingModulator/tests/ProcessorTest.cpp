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

    void setParameterValue (MyFirstRingModulatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        if (auto* parameter = processor.getValueTreeState().getParameter (parameterID))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstRingModulatorAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstRingModulatorAudioProcessor& processor,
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

        if (amplitude < 1.0f)
            buffer.applyGain (amplitude);

        return buffer;
    }

    float rmsOf (const juce::AudioBuffer<float>& buffer, int channel)
    {
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = (double) buffer.getSample (channel, i);
            sum += value * value;
        }

        return (float) std::sqrt (sum / (double) buffer.getNumSamples());
    }

    /** Amplitude of one frequency in a block, normalised so a full-scale sine
        reads 1.0. */
    double goertzelMagnitude (const juce::AudioBuffer<float>& buffer, int channel,
                              double frequency)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto s0 = (double) buffer.getSample (channel, i) + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto real = s1 - s2 * std::cos (omega);
        const auto imaginary = s2 * std::sin (omega);

        return std::sqrt (real * real + imaginary * imaginary) * 2.0
               / (double) buffer.getNumSamples();
    }

    float maximumDifference (const juce::AudioBuffer<float>& a,
                             const juce::AudioBuffer<float>& b)
    {
        float maximum = 0.0f;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = 0; i < a.getNumSamples(); ++i)
                maximum = juce::jmax (maximum,
                                      std::abs (a.getSample (channel, i) - b.getSample (channel, i)));

        return maximum;
    }
}

int main()
{
    //==========================================================================
    // Silence in, silence out: the carrier must not add a DC term or a noise
    // floor of its own.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize);
        buffer.clear();
        processAll (processor, buffer);

        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 1.0e-9f,
               "silence stays exactly silent");
    }

    //==========================================================================
    // Mix 0 % is a bit-exact copy, which is what a mix control has to promise.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.1);
        auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 0.0f), "mix 0 % is bit-exact dry");
    }

    //==========================================================================
    // Both bypass paths must be bit-exact. The parameter path fades over 20 ms,
    // so the comparison happens after the smoother has arrived.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        juce::AudioBuffer<float> settle (2, blockSize);
        settle.clear();

        for (int block = 0; block < 8; ++block)
            processAll (processor, settle);

        auto buffer = makeSine (1000.0, 0.1);
        auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 0.0f), "the bypass parameter is bit-exact");

        MyFirstRingModulatorAudioProcessor hostProcessor;
        prepare (hostProcessor);
        setParameterValue (hostProcessor, ParamIDs::bypass, 0.0f);

        // The host path fades to dry as well, so let the smoother arrive first.
        juce::AudioBuffer<float> hostSettle (2, blockSize);
        hostSettle.clear();

        for (int block = 0; block < 8; ++block)
            processAll (hostProcessor, hostSettle, true);

        auto hostBuffer = makeSine (1000.0, 0.1);
        auto hostDry = hostBuffer;

        processAll (hostProcessor, hostBuffer, true);

        check (buffersMatch (hostBuffer, hostDry, 0.0f),
               "processBlockBypassed() is bit-exact");
    }

    //==========================================================================
    // Spectrum: 1000 Hz input x 440 Hz carrier leaves 560 Hz and 1440 Hz only.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto lower = goertzelMagnitude (buffer, 0, 560.0);
        const auto upper = goertzelMagnitude (buffer, 0, 1440.0);
        const auto carrier = goertzelMagnitude (buffer, 0, 1000.0);

        check (std::abs (lower - 0.5) < 0.01, "the difference sideband sits at half scale");
        check (std::abs (upper - 0.5) < 0.01, "the sum sideband sits at half scale");
        check (carrier < 0.01, "the unmodulated input frequency is gone");
    }

    //==========================================================================
    // Output trim scales the modulated signal and nothing else.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        auto unity = makeSine (1000.0, 0.2, 1.0f);
        processAll (processor, unity);

        setParameterValue (processor, ParamIDs::output, -12.0f);
        prepare (processor);

        auto trimmed = makeSine (1000.0, 0.2, 1.0f);
        processAll (processor, trimmed);

        const auto ratio = rmsOf (trimmed, 0) / rmsOf (unity, 0);

        check (std::abs (ratio - 0.2512f) < 0.005f,
               "the output trim applies the requested decibels");
    }

    //==========================================================================
    // Spread offsets the right-hand carrier. At 0 deg the two channels are the
    // same; at 180 deg they are inverted, which widens a mono source.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::spread, 0.0f);
        prepare (processor);

        auto narrow = makeSine (1000.0, 0.1, 0.5f);
        processAll (processor, narrow);

        juce::AudioBuffer<float> left (1, narrow.getNumSamples());
        juce::AudioBuffer<float> right (1, narrow.getNumSamples());
        left.copyFrom (0, 0, narrow, 0, 0, narrow.getNumSamples());
        right.copyFrom (0, 0, narrow, 1, 0, narrow.getNumSamples());

        check (maximumDifference (left, right) < 1.0e-7f, "0 deg keeps left and right equal");

        setParameterValue (processor, ParamIDs::spread, 180.0f);
        prepare (processor);

        auto wide = makeSine (1000.0, 0.1, 0.5f);
        processAll (processor, wide);

        juce::AudioBuffer<float> wideLeft (1, wide.getNumSamples());
        juce::AudioBuffer<float> wideRight (1, wide.getNumSamples());
        wideLeft.copyFrom (0, 0, wide, 0, 0, wide.getNumSamples());
        wideRight.copyFrom (0, 0, wide, 1, 0, wide.getNumSamples());

        check (maximumDifference (wideLeft, wideRight) > 0.5f,
               "180 deg inverts the right-hand carrier");
    }

    //==========================================================================
    // Full-scale input with a boost stays finite and bounded by the gain.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2, 1.0f);
        processAll (processor, buffer);

        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "the output stays finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) <= 2.01f,
               "a +6 dB boost stays within the gain");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstRingModulatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 1234.0f);
        setParameterValue (processor, ParamIDs::spread, 90.0f);
        setParameterValue (processor, ParamIDs::mix, 42.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstRingModulatorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto valueOf = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::frequency) - 1234.0f) < 0.1f,
               "the carrier frequency survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::spread) - 90.0f) < 0.1f,
               "the spread survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::mix) - 42.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstRingModulatorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstRingModulatorAudioProcessorEditor> editor (
            static_cast<MyFirstRingModulatorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (520, 360);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* spreadSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("spreadSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* outputSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));

            check (frequencySlider != nullptr && spreadSlider != nullptr
                       && mixSlider != nullptr && outputSlider != nullptr,
                   "all four knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 520
                       && constrainer->getMinimumHeight() == 360,
                   "520x360 is the smallest size the layout allows");

            if (frequencySlider != nullptr && spreadSlider != nullptr
                && mixSlider != nullptr && outputSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 880.0f);
                setParameterValue (editorProcessor, ParamIDs::spread, 45.0f);

                check (std::abs (frequencySlider->getValue() - 880.0) < 0.01,
                       "the carrier frequency parameter reaches its knob");
                check (std::abs (spreadSlider->getValue() - 45.0) < 0.01,
                       "the spread parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (spreadSlider->getBounds())
                           && ! mixSlider->getBounds().intersects (outputSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
