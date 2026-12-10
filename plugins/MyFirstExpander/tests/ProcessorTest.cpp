// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "ExpanderDsp.h"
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

    void setParameterValue (MyFirstExpanderAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstExpanderAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstExpanderAudioProcessor& processor,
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

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                           * frequency * (double) i / sampleRate);
        }

        return buffer;
    }

    float rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return (float) std::sqrt (sum / (double) juce::jmax (1, length));
    }

    bool channelMatches (const juce::AudioBuffer<float>& a, int channelA,
                         const juce::AudioBuffer<float>& b, int channelB,
                         float tolerance = 1.0e-6f)
    {
        if (a.getNumSamples() != b.getNumSamples())
            return false;

        for (int i = 0; i < a.getNumSamples(); ++i)
            if (std::abs (a.getSample (channelA, i) - b.getSample (channelB, i)) > tolerance)
                return false;

        return true;
    }

    float decibels (float ratio)
    {
        return 20.0f * std::log10 (juce::jmax (1.0e-6f, ratio));
    }

    void setHardKnee (MyFirstExpanderAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::knee, 0.0f);
    }
}

int main()
{
    // The gain computer on its own.
    {
        waives::expander::Settings settings;
        settings.thresholdDb = -40.0f;
        settings.ratio = 2.0f;
        settings.kneeDb = 0.0f;
        settings.rangeDb = 40.0f;

        check (approxEqual (waives::expander::gainReductionDb (-40.0f, settings), 0.0f, 1.0e-6f),
               "hard knee: no expansion exactly at the threshold");
        check (approxEqual (waives::expander::gainReductionDb (-30.0f, settings), 0.0f, 1.0e-6f),
               "hard knee: above the threshold the gain is untouched");
        check (approxEqual (waives::expander::gainReductionDb (-60.0f, settings), -20.0f, 1.0e-4f),
               "hard knee: 2 : 1 at 20 dB below the threshold gives -20 dB");

        settings.ratio = 1.0f;
        check (approxEqual (waives::expander::gainReductionDb (-80.0f, settings), 0.0f, 1.0e-6f),
               "1 : 1 is off even far below the threshold");

        settings.ratio = 10.0f;
        settings.rangeDb = 12.0f;
        check (approxEqual (waives::expander::gainReductionDb (-120.0f, settings), -12.0f, 1.0e-4f),
               "the range clamp caps the attenuation");
    }

    // 1 : 1 leaves the signal exactly as it is.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.001f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "ratio 1 : 1 passes a quiet signal through unchanged");
    }

    // Steady-state attenuation matches the ratio.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 2.0f);
        setParameterValue (processor, ParamIDs::range, 40.0f);
        setParameterValue (processor, ParamIDs::attack, 5.0f);
        setParameterValue (processor, ParamIDs::release, 120.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.001f);
        const auto inputRms = rms (buffer, 0, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        const auto measured = decibels (rms (buffer, 0, (int) (0.5 * sampleRate), (int) (0.4 * sampleRate))
                                        / inputRms);
        check (std::abs (measured + 20.0f) < 0.5f,
               "2 : 1 on a signal 20 dB below the threshold attenuates by 20 dB");
    }

    // Range clamps what the ratio would otherwise do.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setParameterValue (processor, ParamIDs::range, 20.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.0001f);
        const auto inputRms = rms (buffer, 0, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        const auto measured = decibels (rms (buffer, 0, (int) (0.5 * sampleRate), (int) (0.4 * sampleRate))
                                        / inputRms);
        check (std::abs (measured + 20.0f) < 0.5f,
               "the range stops 10 : 1 expansion at 20 dB");
    }

    // Above the threshold nothing is touched.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.25f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "a signal above the threshold is not attenuated");
    }

    // A fast attack reaches the attenuation sooner than a slow one.
    {
        MyFirstExpanderAudioProcessor fast;
        setParameterValue (fast, ParamIDs::threshold, -40.0f);
        setParameterValue (fast, ParamIDs::ratio, 10.0f);
        setParameterValue (fast, ParamIDs::range, 40.0f);
        setParameterValue (fast, ParamIDs::release, 200.0f);
        setParameterValue (fast, ParamIDs::attack, 1.0f);
        setHardKnee (fast);
        prepare (fast);

        MyFirstExpanderAudioProcessor slow;
        setParameterValue (slow, ParamIDs::threshold, -40.0f);
        setParameterValue (slow, ParamIDs::ratio, 10.0f);
        setParameterValue (slow, ParamIDs::range, 40.0f);
        setParameterValue (slow, ParamIDs::release, 200.0f);
        setParameterValue (slow, ParamIDs::attack, 50.0f);
        setHardKnee (slow);
        prepare (slow);

        auto fastBuffer = makeSine (1000.0, 0.1, 0.0001f);
        auto slowBuffer = fastBuffer;
        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        const auto windowStart = (int) (0.01 * sampleRate);
        const auto windowLength = (int) (0.02 * sampleRate);
        const auto fastRms = rms (fastBuffer, 0, windowStart, windowLength);
        const auto slowRms = rms (slowBuffer, 0, windowStart, windowLength);

        check (fastRms < slowRms * 0.5f,
               "a 1 ms attack attenuates sooner than a 50 ms attack");
    }

    // Stereo link: the loud channel decides for both.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setHardKnee (processor);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        auto* left  = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto phase = 2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / sampleRate;
            left[i]  = 0.25f * (float) std::sin (phase);
            right[i] = 0.001f * (float) std::sin (phase);
        }

        const auto reference = buffer;

        processAll (processor, buffer);

        check (channelMatches (buffer, 1, reference, 1, 1.0e-6f),
               "a quiet channel is not expanded while the linked channel is above the threshold");
    }

    // Both channels below the threshold get the same gain.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setHardKnee (processor);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        auto* left  = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto phase = 2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / sampleRate;
            left[i]  = 0.001f  * (float) std::sin (phase);
            right[i] = 0.0005f * (float) std::sin (phase);
        }

        const auto leftInput  = rms (buffer, 0, 0, buffer.getNumSamples());
        const auto rightInput = rms (buffer, 1, 0, buffer.getNumSamples());
        processAll (processor, buffer);

        const auto leftGain  = rms (buffer, 0, (int) (0.5 * sampleRate), (int) (0.4 * sampleRate)) / leftInput;
        const auto rightGain = rms (buffer, 1, (int) (0.5 * sampleRate), (int) (0.4 * sampleRate)) / rightInput;

        check (std::abs (decibels (leftGain) - decibels (rightGain)) < 0.5f,
               "both channels are attenuated by the same amount");
        check (leftGain < 0.95f, "a signal below the threshold is attenuated");
    }

    // Mix 0 % is the untouched input.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.0005f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f), "mix 0 % is exactly the dry signal");
    }

    // The host bypass path is also exactly dry.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ratio, 10.0f);
        setHardKnee (processor);
        prepare (processor);

        auto settle = makeSine (1000.0, 0.1, 0.0005f);
        processAll (processor, settle, true);

        auto buffer = makeSine (1000.0, 0.25, 0.0005f);
        const auto reference = buffer;
        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "processBlockBypassed() is exactly the dry signal");
    }

    // The gain reduction meter holds a peak and clears on read.
    {
        MyFirstExpanderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setHardKnee (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.001f);
        processAll (processor, buffer);

        const auto peak = processor.readGainReductionDb();
        check (peak > 5.0f, "the meter reports the gain reduction");
        check (approxEqual (processor.readGainReductionDb(), 0.0f, 1.0e-6f),
               "reading the meter clears it");
    }

    // State round-trip.
    {
        MyFirstExpanderAudioProcessor first;
        setParameterValue (first, ParamIDs::threshold, -55.0f);
        setParameterValue (first, ParamIDs::ratio, 6.0f);
        setParameterValue (first, ParamIDs::range, 18.0f);

        juce::MemoryBlock state;
        first.getStateInformation (state);

        MyFirstExpanderAudioProcessor second;
        second.setStateInformation (state.getData(), (int) state.getSize());

        auto& parameters = second.getValueTreeState();
        check (std::abs (parameters.getRawParameterValue (ParamIDs::threshold)->load() + 55.0f) < 1.0e-3f,
               "the threshold survives save and restore");
        check (std::abs (parameters.getRawParameterValue (ParamIDs::ratio)->load() - 6.0f) < 1.0e-3f,
               "the ratio survives save and restore");
        check (std::abs (parameters.getRawParameterValue (ParamIDs::range)->load() - 18.0f) < 1.0e-3f,
               "the range survives save and restore");
    }

    // Editor.
    {
        MyFirstExpanderAudioProcessor processor;
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

        check (editor != nullptr, "createEditor() returns an editor");
        check (editor->findChildWithID ("thresholdSlider") != nullptr,
               "the threshold knob is in the editor");
        check (editor->findChildWithID ("bypassButton") != nullptr,
               "the bypass button is in the editor");
    }

    return report();
}
