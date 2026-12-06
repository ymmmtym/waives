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

    void setParameterValue (MyFirstClipperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstClipperAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstClipperAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeConstant (float value, int channels, int numSamples)
    {
        juce::AudioBuffer<float> buffer (channels, numSamples);

        for (int channel = 0; channel < channels; ++channel)
            buffer.clear (channel, 0, numSamples);

        for (int channel = 0; channel < channels; ++channel)
            for (int i = 0; i < numSamples; ++i)
                buffer.setSample (channel, i, value);

        return buffer;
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

    bool allSamplesMatch (const juce::AudioBuffer<float>& buffer, float expected,
                          float tolerance = 1.0e-6f, int start = 0)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = start; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]) || std::abs (samples[i] - expected) > tolerance)
                    return false;
        }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer, int start = 0)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = start; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (samples[i]));
        }

        return peak;
    }
}

int main()
{
    const auto thresholdAt6Db = juce::Decibels::decibelsToGain (-6.0f);

    //==========================================================================
    // Mix 0 %, bypass parameter and host bypass all have to return the input
    // untouched, and exactly so, not merely close.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -12.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.1, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "mix 0 % leaves the input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.1, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter leaves the input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -12.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2, 0.9f);
        const auto reference = buffer;

        // The bypass fade takes 20 ms, so compare after it has settled.
        processAll (processor, buffer, true);

        check (buffersMatchFrom (buffer, reference, 2000),
               "processBlockBypassed() is the identity");
        processor.releaseResources();
    }

    //==========================================================================
    // Below the knee the curve is the identity.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -3.0f);
        setParameterValue (processor, ParamIDs::knee, 3.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.1, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "a signal below the knee passes untouched");
        check (processor.getGainReductionDb() <= 0.0f,
               "the meter reports nothing when the signal stays below the knee");
        processor.releaseResources();
    }

    //==========================================================================
    // A hard knee (0 dB) clamps at the threshold and keeps the sign.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor);

        auto buffer = makeConstant (2.0f, 2, 2048);
        processAll (processor, buffer);

        check (allSamplesMatch (buffer, thresholdAt6Db),
               "a hard clip clamps a +2.0 input to the -6 dB threshold");

        auto negative = makeConstant (-2.0f, 2, 2048);
        processAll (processor, negative);

        check (allSamplesMatch (negative, -thresholdAt6Db),
               "a hard clip keeps the sign of a negative input");

        check (std::abs (processor.getGainReductionDb() - 12.04f) < 0.2f,
               "the meter reports the clipping depth (about 12 dB here)");
        check (processor.getGainReductionDb() <= 0.0f,
               "reading the meter clears it");
        processor.releaseResources();
    }

    //==========================================================================
    // A soft knee starts reducing before the threshold instead of waiting for
    // it, which is what makes the corner less audible.
    {
        MyFirstClipperAudioProcessor hardProcessor;
        setParameterValue (hardProcessor, ParamIDs::threshold, -6.0f);
        setParameterValue (hardProcessor, ParamIDs::knee, 0.0f);
        prepare (hardProcessor);

        auto hardBuffer = makeConstant (0.7f, 2, 2048);
        processAll (hardProcessor, hardBuffer);

        MyFirstClipperAudioProcessor softProcessor;
        setParameterValue (softProcessor, ParamIDs::threshold, -6.0f);
        setParameterValue (softProcessor, ParamIDs::knee, 6.0f);
        prepare (softProcessor);

        auto softBuffer = makeConstant (0.7f, 2, 2048);
        processAll (softProcessor, softBuffer);

        const auto hardValue = hardBuffer.getSample (0, 1024);
        const auto softValue = softBuffer.getSample (0, 1024);

        check (softValue < hardValue - 0.01f,
               "a soft knee reduces a 0.7 input more than a hard clip does");
        check (softValue > 0.0f && softValue < thresholdAt6Db,
               "the soft knee stays inside the ceiling");
        softProcessor.releaseResources();
        hardProcessor.releaseResources();
    }

    //==========================================================================
    // Nothing ever leaves the clipper above the threshold, however hard it is
    // driven, and the output trim scales the result.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 12.0f);
        prepare (processor);

        auto buffer = makeSine (110.0, 0.1, 3.0f);
        processAll (processor, buffer);

        check (peakMagnitude (buffer) <= thresholdAt6Db + 1.0e-6f,
               "the ceiling holds for a +9.5 dBFS input");
        processor.releaseResources();
    }

    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeConstant (2.0f, 2, 2048);
        processAll (processor, buffer);

        check (allSamplesMatch (buffer, thresholdAt6Db * juce::Decibels::decibelsToGain (-6.0f),
                                1.0e-5f),
               "the output trim scales the clipped signal");
        processor.releaseResources();
    }

    //==========================================================================
    // Channels clip independently: a loud left must not duck a quiet right.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 2048);
        buffer.clear();

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            buffer.setSample (0, i, 2.0f);
            buffer.setSample (1, i, 0.1f);
        }

        processAll (processor, buffer);

        bool leftClipped = true;
        bool rightUntouched = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            if (std::abs (buffer.getSample (0, i) - thresholdAt6Db) > 1.0e-6f)
                leftClipped = false;

            if (std::abs (buffer.getSample (1, i) - 0.1f) > 1.0e-6f)
                rightUntouched = false;
        }

        check (leftClipped, "the loud channel is clipped to the ceiling");
        check (rightUntouched, "the quiet channel is untouched");
        processor.releaseResources();
    }

    //==========================================================================
    // Mono still works: the clipper is a per-channel transfer curve.
    {
        MyFirstClipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        prepare (processor, 1);

        auto buffer = makeConstant (2.0f, 1, 1024);
        processAll (processor, buffer);

        check (allSamplesMatch (buffer, thresholdAt6Db),
               "mono input is clipped to the ceiling too");
        processor.releaseResources();
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstClipperAudioProcessor source;
        setParameterValue (source, ParamIDs::threshold, -12.0f);
        setParameterValue (source, ParamIDs::knee, 8.0f);
        setParameterValue (source, ParamIDs::output, 3.5f);
        setParameterValue (source, ParamIDs::mix, 60.0f);
        prepare (source);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstClipperAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* knee      = restored.getValueTreeState().getParameter (ParamIDs::knee);
        auto* output    = restored.getValueTreeState().getParameter (ParamIDs::output);
        auto* mix       = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 12.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (knee->convertFrom0to1 (knee->getValue()) - 8.0f) < 0.1f,
               "the knee survives a state round-trip");
        check (std::abs (output->convertFrom0to1 (output->getValue()) - 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 60.0f) < 0.1f,
               "the mix survives a state round-trip");

        source.releaseResources();
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstClipperAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstClipperAudioProcessorEditor> editor (
            static_cast<MyFirstClipperAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* kneeSlider      = dynamic_cast<juce::Slider*> (editor->findChildWithID ("kneeSlider"));
            auto* outputSlider    = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));
            auto* mixSlider       = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && kneeSlider != nullptr
                       && outputSlider != nullptr && mixSlider != nullptr,
                   "the threshold, knee, output and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && kneeSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -9.0f);
                setParameterValue (editorProcessor, ParamIDs::knee, 6.0f);

                check (std::abs (thresholdSlider->getValue() + 9.0) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (kneeSlider->getValue() - 6.0) < 0.01,
                       "the knee parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (kneeSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
