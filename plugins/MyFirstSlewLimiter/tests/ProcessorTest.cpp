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

    void setParameterValue (MyFirstSlewLimiterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSlewLimiterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSlewLimiterAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false)
    {
        juce::MidiBuffer midi;

        for (int offset = 0; offset < buffer.getNumSamples(); offset += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - offset);
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), offset, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    // Runs about four seconds of silence so every smoothed value and the
    // limiter state settle, then the measurements see the steady state.
    void settle (MyFirstSlewLimiterAudioProcessor& processor, bool hostBypass = false)
    {
        juce::AudioBuffer<float> buffer (2, 4096);

        for (int block = 0; block < 48; ++block)
        {
            buffer.clear();
            processAll (processor, buffer, hostBypass);
        }
    }

    float maxSampleDelta (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto* samples = buffer.getReadPointer (channel);
        float maximum = 0.0f;

        for (int i = 1; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum, std::abs (samples[i] - samples[i - 1]));

        return maximum;
    }

    float rms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto* samples = buffer.getReadPointer (channel);
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            sum += (double) samples[i] * (double) samples[i];

        return (float) std::sqrt (sum / (double) juce::jmax (1, buffer.getNumSamples()));
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    // The step the plugin derives for a rate parameter, so the tests assert
    // against the same number the DSP uses.
    float stepFor (float hertz)
    {
        return (float) (2.0 * juce::MathConstants<double>::pi * (double) hertz / sampleRate);
    }

    constexpr float testRate = 1000.0f;
}

int main()
{
    //==========================================================================
    {
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == 0, "the limiter reports no latency");
        check (approxEqual ((float) processor.getTailLengthSeconds(), 0.0f, 0.0f),
               "the limiter adds no tail");

        // 440 Hz at a 300 Hz slew rate is above the limit, so the waveform is
        // reshaped. 100 Hz at 8000 Hz is below it and has to pass untouched.
        setParameterValue (processor, ParamIDs::rate, 300.0f);
        settle (processor);

        juce::AudioBuffer<float> fast (2, 2048);
        fillWithSine (fast, 440.0, sampleRate);
        juce::AudioBuffer<float> fastReference (fast);
        processAll (processor, fast);

        check (! buffersMatch (fast, fastReference, 1.0e-4f),
               "a 440 Hz sine at a 300 Hz slew rate is reshaped");

        MyFirstSlewLimiterAudioProcessor transparent;
        prepare (transparent);
        setParameterValue (transparent, ParamIDs::rate, 8000.0f);
        settle (transparent);

        juce::AudioBuffer<float> slow (2, 4096);
        fillWithSine (slow, 100.0, sampleRate);
        juce::AudioBuffer<float> slowReference (slow);
        processAll (transparent, slow);

        check (buffersMatch (slow, slowReference, 0.0f),
               "a 100 Hz sine at an 8000 Hz slew rate passes bit-exact");
    }

    //==========================================================================
    {
        // The bound itself: no sample may move further than the rate allows.
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, testRate);
        setParameterValue (processor, ParamIDs::shape, 0.0f);
        settle (processor);

        const auto expectedStep = stepFor (testRate);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 10000.0, sampleRate);
        buffer.applyGain (0.9f);

        const auto inputDelta = maxSampleDelta (buffer, 0);
        const auto inputRms = rms (buffer, 0);
        processAll (processor, buffer);

        check (inputDelta > 5.0f * expectedStep,
               "the 10 kHz input moves far faster than the slew limit");
        check (maxSampleDelta (buffer, 0) <= expectedStep * 1.001f,
               "hard mode never moves further than the slew limit");
        check (rms (buffer, 0) < 0.5f * inputRms,
               "far above the slew rate the limiter acts like a low-pass");
        check (approxEqual (processor.getCurrentMaxStep(), expectedStep, 1.0e-4f),
               "the reported step matches the parameter");

        // Just above the rate the waveform has time to reach its peak, so the
        // level is kept and only the edges are rounded.
        juce::AudioBuffer<float> near (2, 4096);
        fillWithSine (near, 1500.0, sampleRate);
        near.applyGain (0.9f);

        const auto nearRms = rms (near, 0);
        processAll (processor, near);

        check (rms (near, 0) > 0.85f * nearRms,
               "just above the slew rate the level is preserved");
        check (maxSampleDelta (near, 0) <= expectedStep * 1.001f,
               "the rounded waveform still respects the limit");
    }

    //==========================================================================
    {
        // Soft mode shares the same bound but rounds the edge instead of kinking
        // it, so it must not equal the hard-mode output.
        MyFirstSlewLimiterAudioProcessor soft;
        prepare (soft);
        setParameterValue (soft, ParamIDs::rate, testRate);
        setParameterValue (soft, ParamIDs::shape, 1.0f);
        settle (soft);

        juce::AudioBuffer<float> buffer (2, 2048);
        fillWithSine (buffer, 1500.0, sampleRate);
        buffer.applyGain (0.9f);
        processAll (soft, buffer);

        check (maxSampleDelta (buffer, 0) <= stepFor (testRate) * 1.001f,
               "soft mode never moves further than the slew limit");
        check (rms (buffer, 0) > 0.5f, "soft mode keeps the signal alive");

        MyFirstSlewLimiterAudioProcessor hard;
        prepare (hard);
        setParameterValue (hard, ParamIDs::rate, testRate);
        setParameterValue (hard, ParamIDs::shape, 0.0f);
        settle (hard);

        juce::AudioBuffer<float> hardBuffer (2, 2048);
        fillWithSine (hardBuffer, 1500.0, sampleRate);
        hardBuffer.applyGain (0.9f);
        processAll (hard, hardBuffer);

        check (! buffersMatch (buffer, hardBuffer, 1.0e-4f),
               "soft and hard modes shape the same edge differently");
    }

    //==========================================================================
    {
        // A full-scale step is the clearest demonstration: the output climbs
        // towards it one slew step at a time instead of jumping.
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, testRate);
        settle (processor);

        const auto expectedStep = stepFor (testRate);

        juce::AudioBuffer<float> dc (2, 64);

        for (int channel = 0; channel < dc.getNumChannels(); ++channel)
            for (int i = 0; i < dc.getNumSamples(); ++i)
                dc.setSample (channel, i, 1.0f);

        processAll (processor, dc);

        check (approxEqual (dc.getSample (0, 0), expectedStep, 1.0e-3f),
               "a full-scale step leaves in exactly one slew step");
        check (approxEqual (dc.getSample (0, 1), 2.0f * expectedStep, 1.0e-3f),
               "the next sample adds one more slew step");
        check (dc.getSample (0, 20) > 0.99f, "the step has arrived after 20 samples");
    }

    //==========================================================================
    {
        // Mix 0 % and both bypass routes have to be the untouched input.
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 300.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        settle (processor);

        juce::AudioBuffer<float> buffer (2, 2048);
        fillWithSine (buffer, 9000.0, sampleRate);
        juce::AudioBuffer<float> reference (buffer);
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f), "mix 0 % is a bit-exact passthrough");

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        settle (processor);

        fillWithSine (buffer, 9000.0, sampleRate);
        reference.makeCopyOf (buffer);
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "the bypass parameter is a bit-exact passthrough");

        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        settle (processor, true);

        fillWithSine (buffer, 9000.0, sampleRate);
        reference.makeCopyOf (buffer);
        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 0.0f),
               "the host bypass is a bit-exact passthrough");

        settle (processor);

        juce::AudioBuffer<float> silence (2, 2048);
        silence.clear();
        processAll (processor, silence);

        check (rms (silence, 0) < 1.0e-6f, "silence in stays silent");
        check (allFinite (silence), "the output is free of NaN and infinities");
    }

    //==========================================================================
    {
        // Both channels run through the same limit, so identical input stays
        // identical and the image does not drift.
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 2000.0f);

        juce::AudioBuffer<float> buffer (2, 2048);
        fillWithSine (buffer, 12000.0, sampleRate);
        buffer.copyFrom (1, 0, buffer, 0, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        check (allFinite (buffer), "a limited 12 kHz sine stays finite");
        check (approxEqual (buffer.getSample (0, 777), buffer.getSample (1, 777), 0.0f),
               "identical channels stay identical (linked limiting)");
    }

    //==========================================================================
    {
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 2500.0f);
        setParameterValue (processor, ParamIDs::shape, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 35.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstSlewLimiterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredState = restored.getValueTreeState();

        check (approxEqual (restoredState.getRawParameterValue (ParamIDs::rate)->load(), 2500.0f, 0.5f),
               "the slew rate survives a save / load round trip");
        check (approxEqual (restoredState.getRawParameterValue (ParamIDs::mix)->load(), 35.0f, 0.1f),
               "the mix survives a save / load round trip");
        check (approxEqual (restoredState.getRawParameterValue (ParamIDs::shape)->load(), 1.0f, 0.01f),
               "the shape survives a save / load round trip");
    }

    //==========================================================================
    {
        // Mono buffers are valid too: there is no second channel to touch.
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor, 1);
        setParameterValue (processor, ParamIDs::rate, testRate);
        settle (processor);

        juce::AudioBuffer<float> buffer (1, 1024);
        fillWithSine (buffer, 10000.0, sampleRate);
        processAll (processor, buffer);

        check (maxSampleDelta (buffer, 0) <= stepFor (testRate) * 1.001f,
               "a mono buffer is limited as well");
    }

    //==========================================================================
    {
        MyFirstSlewLimiterAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr, "the editor is created");

        if (editor != nullptr)
        {
            editor->setSize (420, 280);

            auto* rateSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("rateSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* shapeBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("shapeBox"));

            check (rateSlider != nullptr && mixSlider != nullptr && shapeBox != nullptr,
                   "the editor exposes both knobs and the shape menu");

            if (rateSlider != nullptr && mixSlider != nullptr && shapeBox != nullptr)
            {
                setParameterValue (processor, ParamIDs::rate, 1200.0f);
                setParameterValue (processor, ParamIDs::mix, 60.0f);
                setParameterValue (processor, ParamIDs::shape, 1.0f);

                check (std::abs (rateSlider->getValue() - 1200.0) < 0.5,
                       "the slew rate parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 60.0) < 0.1,
                       "the mix parameter reaches its knob");
                check (shapeBox->getSelectedItemIndex() == 1,
                       "the shape parameter reaches its menu");
                check (! rateSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        processor.releaseResources();
    }

    return waives::test::report();
}
