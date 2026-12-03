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

    void setParameterValue (MyFirstDeEsserAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeEsserAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeEsserAudioProcessor& processor,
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

        if (amplitude != 1.0f)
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    /** Single-bin magnitude in dB, so one tone can be measured inside a mix
        without filtering the other one out first. */
    double toneMagnitudeDb (const juce::AudioBuffer<float>& buffer, int channel,
                            double frequency, int start, int length)
    {
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0;
        double imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto phase = increment * i;
            const auto value = (double) buffer.getSample (channel, start + i);
            real += value * std::cos (phase);
            imaginary += value * std::sin (phase);
        }

        const auto magnitude = 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
        return juce::Decibels::gainToDecibels (magnitude, -120.0);
    }

    juce::AudioBuffer<float> makeTwoTone (double lowFrequency, double highFrequency,
                                          float lowAmplitude, float highAmplitude,
                                          double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));

        const auto lowIncrement = 2.0 * juce::MathConstants<double>::pi * lowFrequency / sampleRate;
        const auto highIncrement = 2.0 * juce::MathConstants<double>::pi * highFrequency / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = lowAmplitude * (float) std::sin (lowIncrement * i)
                             + highAmplitude * (float) std::sin (highIncrement * i);
        }

        return buffer;
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % is the untouched input, even while the detector is reducing.
    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (9000.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // A loud sibilant band is pulled down by about the range, measured against
    // the same split with the detector effectively disabled.
    {
        MyFirstDeEsserAudioProcessor reference;
        MyFirstDeEsserAudioProcessor compressing;

        for (auto* processor : { &reference, &compressing })
        {
            setParameterValue (*processor, ParamIDs::frequency, 4000.0f);
            setParameterValue (*processor, ParamIDs::range, 12.0f);
            setParameterValue (*processor, ParamIDs::attack, 2.0f);
            setParameterValue (*processor, ParamIDs::release, 80.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        setParameterValue (reference, ParamIDs::threshold, 0.0f);
        setParameterValue (compressing, ParamIDs::threshold, -30.0f);

        auto referenceBuffer = makeSine (12000.0, 1.0);
        auto compressedBuffer = referenceBuffer;

        processAll (reference, referenceBuffer);
        processAll (compressing, compressedBuffer);

        const auto start = referenceBuffer.getNumSamples() / 2;
        const auto length = referenceBuffer.getNumSamples() - start;

        const auto reduction = toneMagnitudeDb (referenceBuffer, 0, 12000.0, start, length)
                               - toneMagnitudeDb (compressedBuffer, 0, 12000.0, start, length);

        check (reduction > 10.0 && reduction < 18.0,
               "a 12 kHz tone above the threshold is reduced by at least the 10 dB of range");
    }

    //==========================================================================
    // Split band: the sibilant is reduced while a low tone in the same signal
    // keeps its level.
    {
        MyFirstDeEsserAudioProcessor reference;
        MyFirstDeEsserAudioProcessor compressing;

        for (auto* processor : { &reference, &compressing })
        {
            setParameterValue (*processor, ParamIDs::frequency, 6500.0f);
            setParameterValue (*processor, ParamIDs::range, 12.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        setParameterValue (reference, ParamIDs::threshold, 0.0f);
        setParameterValue (compressing, ParamIDs::threshold, -35.0f);

        auto referenceBuffer = makeTwoTone (300.0, 9000.0, 0.5f, 0.15f, 1.0);
        auto compressedBuffer = referenceBuffer;

        processAll (reference, referenceBuffer);
        processAll (compressing, compressedBuffer);

        const auto start = referenceBuffer.getNumSamples() / 2;
        const auto length = referenceBuffer.getNumSamples() - start;

        const auto lowDifference = std::abs (toneMagnitudeDb (referenceBuffer, 0, 300.0, start, length)
                                             - toneMagnitudeDb (compressedBuffer, 0, 300.0, start, length));
        const auto highReduction = toneMagnitudeDb (referenceBuffer, 0, 9000.0, start, length)
                                   - toneMagnitudeDb (compressedBuffer, 0, 9000.0, start, length);

        check (lowDifference < 0.5, "the low band keeps its level while the sibilant is reduced");
        check (highReduction > 8.0, "the 9 kHz component is reduced by more than 8 dB");
    }

    //==========================================================================
    // Listen solos the high band: a low tone almost disappears.
    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 6500.0f);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto attenuation = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (attenuation > 30.0, "listen passes only the high band");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (9000.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::range, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (9000.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // The gain reduction meter holds the peak until it is read, then resets.
    {
        MyFirstDeEsserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::range, 12.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 80.0f);
        prepare (processor);

        auto buffer = makeSine (9000.0, 1.0);
        processAll (processor, buffer);

        const auto peak = processor.getGainReductionDb();

        check (peak > 5.0f, "the meter reports the high band reduction");
        check (std::abs (processor.getGainReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Attack time has to change how fast the detector clamps down.
    {
        MyFirstDeEsserAudioProcessor fast;
        MyFirstDeEsserAudioProcessor slow;

        for (auto* processor : { &fast, &slow })
        {
            setParameterValue (*processor, ParamIDs::threshold, -40.0f);
            setParameterValue (*processor, ParamIDs::range, 24.0f);
            setParameterValue (*processor, ParamIDs::release, 100.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            prepare (*processor);
        }

        setParameterValue (fast, ParamIDs::attack, 0.1f);
        setParameterValue (slow, ParamIDs::attack, 50.0f);

        auto fastBuffer = makeSine (9000.0, 0.01);
        auto slowBuffer = fastBuffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getGainReductionDb() > slow.getGainReductionDb() + 1.0f,
               "a fast attack reduces gain sooner than a slow one");
    }

    //==========================================================================
    // Mono is supported, an asymmetric layout is not.
    {
        MyFirstDeEsserAudioProcessor processor;
        const auto mono = juce::AudioChannelSet::mono();
        const auto stereo = juce::AudioChannelSet::stereo();

        check (processor.isBusesLayoutSupported (makeLayout (mono, mono)),
               "mono is supported");
        check (processor.isBusesLayoutSupported (makeLayout (stereo, stereo)),
               "stereo is supported");
        check (! processor.isBusesLayoutSupported (makeLayout (stereo, mono)),
               "an asymmetric layout is rejected");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDeEsserAudioProcessor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::attack, ParamIDs::release })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 2000.0f, 6500.0f, 999.96f, 1000.0f, 11999.9f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDeEsserAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::frequency, 8200.0f);
        setParameterValue (processor, ParamIDs::threshold, -33.0f);
        setParameterValue (processor, ParamIDs::range, 17.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeEsserAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* frequency = restored.getValueTreeState().getParameter (ParamIDs::frequency);
        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);

        check (std::abs (frequency->convertFrom0to1 (frequency->getValue()) - 8200.0f) < 0.5f,
               "the split frequency survives a state round-trip");
        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 33.0f) < 0.1f,
               "the threshold survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstDeEsserAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDeEsserAudioProcessorEditor> editor (
            static_cast<MyFirstDeEsserAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 440);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (frequencySlider != nullptr && thresholdSlider != nullptr && mixSlider != nullptr,
                   "the frequency, threshold and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 440,
                   "700x440 is the smallest size the layout allows");

            if (frequencySlider != nullptr && thresholdSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 7500.0f);
                setParameterValue (editorProcessor, ParamIDs::threshold, -27.5f);

                check (std::abs (frequencySlider->getValue() - 7500.0) < 0.5,
                       "the frequency parameter reaches its knob");
                check (std::abs (thresholdSlider->getValue() + 27.5) < 0.01,
                       "the threshold parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (thresholdSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
                check (! thresholdSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the second row of knobs does not overlap the first");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
