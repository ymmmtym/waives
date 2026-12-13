// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstMultiTapDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultiTapDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultiTapDelayAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        return buffer;
    }

    float peakInWindow (const juce::AudioBuffer<float>& buffer, int start, int end)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, start, end - start));

        return peak;
    }

    // A flat, centred pattern at full mix: every test starts from this and
    // changes only the parameter it is about.
    void setPattern (MyFirstMultiTapDelayAudioProcessor& processor,
                     float spacingMilliseconds, int taps, float decayDecibels,
                     float feedbackPercent)
    {
        setParameterValue (processor, ParamIDs::time, spacingMilliseconds);
        setParameterValue (processor, ParamIDs::taps, (float) taps);
        setParameterValue (processor, ParamIDs::decay, decayDecibels);
        setParameterValue (processor, ParamIDs::feedback, feedbackPercent);
        setParameterValue (processor, ParamIDs::lowCut, 20.0f);
        setParameterValue (processor, ParamIDs::highCut, 18000.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }
}

int main()
{
    //==========================================================================
    // The taps sit on a grid of `tap spacing` samples.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 50.0f, 4, 0.0f, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse ((int) (sampleRate * 0.5));
        processAll (processor, buffer);

        const auto* left = buffer.getReadPointer (0);
        constexpr int spacing = 2400;   // 50 ms at 48 kHz

        for (int tap = 1; tap <= 4; ++tap)
        {
            const auto index = spacing * tap;
            check (std::abs (left[index] - 1.0f) < 2.0e-3f,
                   "each tap lands on its grid position");
            check (std::abs (left[index + 2]) < 2.0e-3f,
                   "a tap is a single sample, not a smear");
        }

        check (std::abs (left[spacing * 5]) < 1.0e-6f, "no tap beyond the requested count");
        check (std::abs (left[1]) < 1.0e-6f, "the dry impulse is muted at full mix");
    }

    //==========================================================================
    // Tap decay is a per-tap level drop in dB.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 25.0f, 3, 6.0f, 0.0f);   // 1200 samples apart
        prepare (processor);

        auto buffer = makeImpulse (6000);
        processAll (processor, buffer);

        const auto* left = buffer.getReadPointer (0);
        const auto first  = left[1200];
        const auto second = left[2400];
        const auto third  = left[3600];

        check (first > 0.9f && first < 1.1f, "the first tap is at full level");
        check (std::abs (second / first - 0.5f) < 0.02f, "each tap is 6 dB below the previous one");
        check (std::abs (third / first - 0.25f) < 0.02f, "the decay accumulates across taps");
    }

    //==========================================================================
    // Feedback repeats the pattern; without it the line runs dry.
    {
        MyFirstMultiTapDelayAudioProcessor withoutFeedback;
        setPattern (withoutFeedback, 25.0f, 2, 0.0f, 0.0f);
        prepare (withoutFeedback);
        auto quietBuffer = makeImpulse (12000);
        processAll (withoutFeedback, quietBuffer);

        MyFirstMultiTapDelayAudioProcessor withFeedback;
        setPattern (withFeedback, 25.0f, 2, 0.0f, 70.0f);
        prepare (withFeedback);
        auto loudBuffer = makeImpulse (12000);
        processAll (withFeedback, loudBuffer);

        // Two taps 1200 samples apart: the fifth repeat lands at 6000.
        check (peakInWindow (quietBuffer, 5000, 7000) < 1.0e-6f,
               "no feedback leaves no later repeats");
        check (peakInWindow (loudBuffer, 5000, 7000) > 1.0e-3f,
               "feedback repeats the pattern");
    }

    //==========================================================================
    // Eight unity taps at maximum feedback must not run away.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 20.0f, 8, 0.0f, 90.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 2.0));
        fillWithSine (buffer, 100.0, sampleRate);
        processAll (processor, buffer);

        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    finite = false;

        check (finite, "maximum feedback never produces NaN or Inf");
        check (peakInWindow (buffer, 0, buffer.getNumSamples()) < 64.0f,
               "maximum feedback stays bounded");
    }

    //==========================================================================
    // Mix 0 % is an exact pass-through, not just a quiet effect.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 40.0f, 4, 0.0f, 60.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer, 440.0, sampleRate);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference, 0.0f), "mix 0 % is a bit-exact pass-through");
    }

    //==========================================================================
    // Host bypass crossfades to the dry signal, and there is no latency to
    // compensate, so the result is the input sample for sample.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 40.0f, 4, 0.0f, 60.0f);
        prepare (processor);

        const auto total = (int) (sampleRate * 1.0);
        juce::AudioBuffer<float> buffer (2, total);
        fillWithSine (buffer, 220.0, sampleRate);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);          // fill the delay line
        buffer.makeCopyOf (reference);           // start the bypass run from dry input
        processAll (processor, buffer, true);    // host bypass

        const auto tailStart = total - (int) (sampleRate * 0.25);
        bool matched = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = tailStart; i < total; ++i)
                if (std::abs (buffer.getSample (channel, i) - reference.getSample (channel, i)) > 0.0f)
                    matched = false;

        check (matched, "host bypass returns the dry signal bit-exactly");
    }

    //==========================================================================
    // Mono is a supported layout.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setPattern (processor, 30.0f, 3, 3.0f, 40.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 330.0, sampleRate);
        processAll (processor, buffer);

        bool finite = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! std::isfinite (buffer.getSample (0, i)))
                finite = false;

        check (finite, "mono processing stays finite");
        check (peakInWindow (buffer, 0, buffer.getNumSamples()) > 0.0f,
               "mono output is not silent");
    }

    //==========================================================================
    // The parameter's text form must parse back to the same value.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        auto* parameter = processor.getValueTreeState().getParameter (ParamIDs::time);
        const auto normalised = parameter->getValue();
        const auto text = parameter->getText (normalised, 32);

        check (text.contains ("ms"), "the tap spacing formats its unit");
        check (std::abs (parameter->getValueForText (text) - normalised) < 1.0e-3f,
               "the tap spacing text round-trips");
    }

    //==========================================================================
    // State survives a save and reload.
    {
        MyFirstMultiTapDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::taps, 7.0f);
        setParameterValue (processor, ParamIDs::time, 250.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultiTapDelayAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto restoredTaps = restored.getValueTreeState().getRawParameterValue (ParamIDs::taps)->load();
        const auto restoredTime = restored.getValueTreeState().getRawParameterValue (ParamIDs::time)->load();

        check (std::abs (restoredTaps - 7.0f) < 1.0e-3f, "the tap count survives a save and reload");
        check (std::abs (restoredTime - 250.0f) < 0.5f, "the tap spacing survives a save and reload");
    }

    return report();
}
