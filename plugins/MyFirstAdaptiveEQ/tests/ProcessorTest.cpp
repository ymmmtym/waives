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

    void setParameterValue (MyFirstAdaptiveEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAdaptiveEQAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAdaptiveEQAudioProcessor& processor,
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

    void addTone (juce::AudioBuffer<float>& buffer, double frequency, float amplitude)
    {
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] += amplitude * (float) std::sin (increment * i);
        }
    }

    juce::AudioBuffer<float> makeTones (double seconds, std::initializer_list<std::pair<double, float>> tones)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();

        for (const auto& tone : tones)
            addTone (buffer, tone.first, tone.second);

        return buffer;
    }

    // Amplitude of one steady sine, measured by quadrature correlation.
    double toneAmplitude (const juce::AudioBuffer<float>& buffer, int channel,
                          int start, int length, double frequency)
    {
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0, imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            real += value * std::cos (increment * (double) (start + i));
            imaginary += value * std::sin (increment * (double) (start + i));
        }

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    double gainDb (double before, double after)
    {
        return juce::Decibels::gainToDecibels (after / juce::jmax (1.0e-9, before), -120.0);
    }
}

int main()
{
    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        prepare (processor);

        auto reference = makeTones (2.0, { { 100.0, 0.3f }, { 6000.0, 0.3f } });
        auto processed = reference;
        processAll (processor, processed);

        const auto windowStart = (int) (sampleRate * 1.75);
        const auto windowLength = (int) (sampleRate * 0.5);

        const auto highDb = gainDb (toneAmplitude (reference, 0, windowStart, windowLength, 6000.0),
                                    toneAmplitude (processed, 0, windowStart, windowLength, 6000.0));
        const auto lowDb  = gainDb (toneAmplitude (reference, 0, windowStart, windowLength, 100.0),
                                    toneAmplitude (processed, 0, windowStart, windowLength, 100.0));

        check (std::abs (highDb) < 0.05 && std::abs (lowDb) < 0.05,
               "amount 0 % leaves the level untouched (the series split is an all-pass)");

        processor.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto reference = makeTones (2.0, { { 100.0, 0.2f }, { 6000.0, 0.4f } });
        auto processed = reference;
        processAll (processor, processed);

        check (buffersMatch (processed, reference, 1.0e-5f),
               "the bypass parameter is a transparent pass-through");

        processor.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        prepare (processor);

        // The host bypass ramps the wet signal down over 20 ms; settle it first.
        auto warmUp = makeTones (0.3, { { 100.0, 0.2f }, { 6000.0, 0.4f } });
        processAll (processor, warmUp, true);

        auto reference = makeTones (2.0, { { 100.0, 0.2f }, { 6000.0, 0.4f } });
        auto processed = reference;
        processAll (processor, processed, true);

        check (buffersMatch (processed, reference, 1.0e-5f),
               "the host bypass path is a transparent pass-through");

        processor.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto reference = makeTones (2.0, { { 100.0, 0.2f }, { 6000.0, 0.4f } });
        auto processed = reference;
        processAll (processor, processed);

        check (buffersMatch (processed, reference, 1.0e-5f),
               "mix 0 % is a transparent pass-through");

        processor.releaseResources();
    }

    //==========================================================================
    // Harsh material: a quiet low tone with a loud high tone. The high band
    // should be pulled down towards the mid level.
    {
        const auto input = makeTones (2.5, { { 100.0, 0.05f }, { 6000.0, 0.5f } });

        MyFirstAdaptiveEQAudioProcessor referenceProcessor;
        setParameterValue (referenceProcessor, ParamIDs::amount, 0.0f);
        prepare (referenceProcessor);

        auto reference = input;
        processAll (referenceProcessor, reference);

        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        prepare (processor);

        auto processed = input;
        processAll (processor, processed);

        const auto windowStart = (int) (sampleRate * 1.75);
        const auto windowLength = (int) (sampleRate * 0.5);

        const auto before = toneAmplitude (reference, 0, windowStart, windowLength, 6000.0);
        const auto after  = toneAmplitude (processed, 0, windowStart, windowLength, 6000.0);

        const auto lowBefore = toneAmplitude (reference, 0, windowStart, windowLength, 100.0);
        const auto lowAfter  = toneAmplitude (processed, 0, windowStart, windowLength, 100.0);

        check (gainDb (before, after) < -3.0,
               "a loud high band is trimmed towards the target balance");

        check (gainDb (lowBefore, lowAfter) > -1.0,
               "the low band is not pulled down with the high band");

        referenceProcessor.releaseResources();
        processor.releaseResources();
    }

    //==========================================================================
    // Balanced material: one tone per band at the same level. Little correction.
    {
        const auto input = makeTones (2.5, { { 100.0, 0.2f }, { 900.0, 0.2f }, { 6000.0, 0.2f } });

        MyFirstAdaptiveEQAudioProcessor referenceProcessor;
        setParameterValue (referenceProcessor, ParamIDs::amount, 0.0f);
        prepare (referenceProcessor);

        auto reference = input;
        processAll (referenceProcessor, reference);

        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        prepare (processor);

        auto processed = input;
        processAll (processor, processed);

        const auto windowStart = (int) (sampleRate * 1.75);
        const auto windowLength = (int) (sampleRate * 0.5);

        const auto highDb = gainDb (toneAmplitude (reference, 0, windowStart, windowLength, 6000.0),
                                    toneAmplitude (processed, 0, windowStart, windowLength, 6000.0));
        const auto midDb  = gainDb (toneAmplitude (reference, 0, windowStart, windowLength, 900.0),
                                    toneAmplitude (processed, 0, windowStart, windowLength, 900.0));
        const auto lowDb  = gainDb (toneAmplitude (reference, 0, windowStart, windowLength, 100.0),
                                    toneAmplitude (processed, 0, windowStart, windowLength, 100.0));

        check (std::abs (highDb) < 2.0 && std::abs (midDb) < 2.0 && std::abs (lowDb) < 2.0,
               "already balanced material is left close to untouched");

        referenceProcessor.releaseResources();
        processor.releaseResources();
    }

    //==========================================================================
    // Max gain clamps the correction.
    {
        const auto input = makeTones (2.5, { { 100.0, 0.05f }, { 6000.0, 0.5f } });

        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 3.0f);
        prepare (processor);

        auto processed = input;
        processAll (processor, processed);

        const auto windowStart = (int) (sampleRate * 1.75);
        const auto windowLength = (int) (sampleRate * 0.5);

        const auto highDb = gainDb (0.5, toneAmplitude (processed, 0, windowStart, windowLength, 6000.0));

        check (highDb > -4.0 && highDb < -1.0,
               "max gain limits the high-band correction to about 3 dB");

        processor.releaseResources();
    }

    //==========================================================================
    // A lone low tone has no other band to balance against, so it is not cut.
    {
        const auto input = makeTones (2.5, { { 50.0, 0.3f } });

        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::maxGain, 12.0f);
        prepare (processor);

        auto processed = input;
        processAll (processor, processed);

        const auto windowStart = (int) (sampleRate * 1.75);
        const auto windowLength = (int) (sampleRate * 0.5);

        const auto lowDb = gainDb (0.3, toneAmplitude (processed, 0, windowStart, windowLength, 50.0));

        check (std::abs (lowDb) < 1.0,
               "a lone low band is left alone instead of being forced to the target share");

        processor.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor, 1);

        auto buffer = makeTones (1.0, { { 100.0, 0.2f }, { 6000.0, 0.2f } });
        buffer.setSize (1, buffer.getNumSamples(), true, true, true);
        processAll (processor, buffer);

        auto finite = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            finite = finite && std::isfinite (buffer.getSample (0, i));

        check (finite, "a mono buffer stays finite");

        processor.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::amount, 42.0f);
        setParameterValue (processor, ParamIDs::speed, 800.0f);
        setParameterValue (processor, ParamIDs::maxGain, 4.5f);
        setParameterValue (processor, ParamIDs::target, 2.0f);
        setParameterValue (processor, ParamIDs::mix, 65.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstAdaptiveEQAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& parameters = restored.getValueTreeState();
        const auto close = [] (float a, float b) { return std::abs (a - b) < 1.0e-3f; };

        check (close (parameters.getRawParameterValue (ParamIDs::amount)->load(), 42.0f)
                   && close (parameters.getRawParameterValue (ParamIDs::speed)->load(), 800.0f)
                   && close (parameters.getRawParameterValue (ParamIDs::maxGain)->load(), 4.5f)
                   && close (parameters.getRawParameterValue (ParamIDs::target)->load(), 2.0f)
                   && close (parameters.getRawParameterValue (ParamIDs::mix)->load(), 65.0f),
               "the state round-trips through save and load");

        processor.releaseResources();
        restored.releaseResources();
    }

    //==========================================================================
    {
        MyFirstAdaptiveEQAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (editorProcessor.createEditor());

        check (editor != nullptr, "the processor creates an editor");

        if (editor != nullptr)
        {
            auto* amountSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("amountSlider"));
            auto* speedSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("speedSlider"));
            auto* maxGainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("maxGainSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* targetBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("targetBox"));

            check (amountSlider != nullptr && speedSlider != nullptr
                       && maxGainSlider != nullptr && mixSlider != nullptr
                       && targetBox != nullptr,
                   "the four knobs and the target menu are there");

            if (amountSlider != nullptr && mixSlider != nullptr && targetBox != nullptr)
            {
                check (! amountSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
                check (targetBox->getNumItems() == 3,
                       "the target menu lists the three curves");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
