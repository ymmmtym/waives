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
    constexpr int latency = MyFirstFrequencyShifterAudioProcessor::latencySamples;

    void setParameterValue (MyFirstFrequencyShifterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        if (auto* parameter = processor.getValueTreeState().getParameter (parameterID))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstFrequencyShifterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFrequencyShifterAudioProcessor& processor,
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

    juce::AudioBuffer<float> copyOf (const juce::AudioBuffer<float>& source)
    {
        juce::AudioBuffer<float> copy (source.getNumChannels(), source.getNumSamples());
        copy.makeCopyOf (source);
        return copy;
    }

    /** Amplitude of one frequency in a block, normalised so a full-scale sine
        reads 1.0. */
    double goertzelMagnitude (const juce::AudioBuffer<float>& buffer, int channel,
                              double frequency, int start, int length)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto s0 = (double) buffer.getSample (channel, start + i) + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto real = s1 - s2 * std::cos (omega);
        const auto imaginary = s2 * std::sin (omega);

        return std::sqrt (real * real + imaginary * imaginary) * 2.0 / (double) length;
    }

    /** Largest sample difference between the output and the input delayed by
        `delay` samples, from `start` onwards. */
    float maximumDifferenceFromDelayed (const juce::AudioBuffer<float>& reference,
                                        const juce::AudioBuffer<float>& processed,
                                        int start, int delay)
    {
        float maximum = 0.0f;

        for (int channel = 0; channel < reference.getNumChannels(); ++channel)
        {
            for (int i = start; i < reference.getNumSamples(); ++i)
            {
                const auto delayed = i >= delay ? reference.getSample (channel, i - delay) : 0.0f;

                maximum = juce::jmax (maximum,
                                      std::abs (processed.getSample (channel, i) - delayed));
            }
        }

        return maximum;
    }

    float rmsOf (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return (float) std::sqrt (sum / (double) length);
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    constexpr int analysisStart = 4800;    // 100 ms, past the FIR settling time
    constexpr int analysisLength = 24000;  // 0.5 s, every test frequency lands on a bin
}

int main()
{
    //==========================================================================
    // Silence in, silence out: the transformer must not add a noise floor.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 200.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        processAll (processor, buffer);

        check (isFinite (buffer), "silence produces finite output");
        check (! (buffer.getMagnitude (0, buffer.getNumSamples()) > 0.0f),
               "silence stays exactly silent");
    }

    //==========================================================================
    // Mix 0 % is the untouched dry signal, only delayed by the transformer.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 300.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        const auto reference = copyOf (buffer);
        processAll (processor, buffer);

        check (maximumDifferenceFromDelayed (reference, buffer, 0, latency) < 1.0e-7f,
               "Mix 0 % is a bit-exact copy of the input, delayed by the reported latency");
    }

    //==========================================================================
    // The parameter bypass is the same path, so it must be exact as well.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 300.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        const auto reference = copyOf (buffer);
        processAll (processor, buffer);

        check (maximumDifferenceFromDelayed (reference, buffer, 0, latency) < 1.0e-7f,
               "the bypass parameter passes the delayed dry signal bit-exactly");
    }

    //==========================================================================
    // Host bypass: the crossfade takes 20 ms, then it must be the dry signal.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 300.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        const auto reference = copyOf (buffer);
        processAll (processor, buffer, true);

        check (maximumDifferenceFromDelayed (reference, buffer, analysisStart, latency) < 1.0e-6f,
               "processBlockBypassed() settles onto the delayed dry signal");
    }

    //==========================================================================
    // Latency is reported so the host can compensate it.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == latency,
               "reports the Hilbert transformer latency");
        check (latency == 64, "the reported latency is the 64-sample kernel centre");
    }

    //==========================================================================
    // Single sideband: +200 Hz moves 1 kHz to 1.2 kHz and leaves nothing behind.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 200.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto shifted = goertzelMagnitude (buffer, 0, 1200.0, analysisStart, analysisLength);
        const auto image = goertzelMagnitude (buffer, 0, 800.0, analysisStart, analysisLength);
        const auto original = goertzelMagnitude (buffer, 0, 1000.0, analysisStart, analysisLength);

        std::printf ("  +200 Hz: 1200 Hz %.4f, 800 Hz %.4f, 1000 Hz %.4f\n",
                     shifted, image, original);

        check (std::abs (shifted - 0.5) < 0.05,
               "+200 Hz puts the 1 kHz tone at 1.2 kHz with its original amplitude");
        check (image < 0.05, "the lower sideband is suppressed by more than 20 dB");
        check (original < 0.05, "the unshifted tone is gone (single sideband)");
    }

    //==========================================================================
    // A negative shift moves the same tone down.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, -200.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto shifted = goertzelMagnitude (buffer, 0, 800.0, analysisStart, analysisLength);
        const auto image = goertzelMagnitude (buffer, 0, 1200.0, analysisStart, analysisLength);

        std::printf ("  -200 Hz: 800 Hz %.4f, 1200 Hz %.4f\n", shifted, image);

        check (std::abs (shifted - 0.5) < 0.05, "-200 Hz puts the 1 kHz tone at 800 Hz");
        check (image < 0.05, "the upper sideband is suppressed when shifting down");
    }

    //==========================================================================
    // Mix blends the dry tone with the shifted one.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 200.0f);
        setParameterValue (processor, ParamIDs::mix, 50.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto dry = goertzelMagnitude (buffer, 0, 1000.0, analysisStart, analysisLength);
        const auto wet = goertzelMagnitude (buffer, 0, 1200.0, analysisStart, analysisLength);

        check (std::abs (dry - 0.25) < 0.05, "Mix 50 % keeps half the dry tone");
        check (std::abs (wet - 0.25) < 0.05, "Mix 50 % adds half the shifted tone");
    }

    //==========================================================================
    // Output trim applies to the shifted signal only.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 200.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto shifted = goertzelMagnitude (buffer, 0, 1200.0, analysisStart, analysisLength);

        std::printf ("  +6 dB output: 1200 Hz %.4f\n", shifted);
        check (std::abs (shifted - 0.5 * 1.9953) < 0.06, "+6 dB output doubles the shifted tone");
    }

    //==========================================================================
    // Offset shifts the right channel further than the left.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 200.0f);
        setParameterValue (processor, ParamIDs::offset, 250.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto leftAt1200 = goertzelMagnitude (buffer, 0, 1200.0, analysisStart, analysisLength);
        const auto leftAt1450 = goertzelMagnitude (buffer, 0, 1450.0, analysisStart, analysisLength);
        const auto rightAt1450 = goertzelMagnitude (buffer, 1, 1450.0, analysisStart, analysisLength);
        const auto rightAt1200 = goertzelMagnitude (buffer, 1, 1200.0, analysisStart, analysisLength);

        check (leftAt1200 > 0.45 && leftAt1450 < 0.05,
               "Offset leaves the left channel at SHIFT");
        check (rightAt1450 > 0.45 && rightAt1200 < 0.05,
               "Offset moves the right channel to SHIFT + OFFSET");
    }

    //==========================================================================
    // Zero shift is transparent apart from the (delayed) DC blocker.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        const auto reference = copyOf (buffer);
        processAll (processor, buffer);

        const auto difference = maximumDifferenceFromDelayed (reference, buffer, analysisStart, latency);
        const auto referenceRms = rmsOf (reference, 0, analysisStart, analysisLength);

        std::printf ("  shift 0: max difference %.5f (reference RMS %.5f)\n",
                     difference, referenceRms);

        check (difference < 0.05f,
               "a zero shift passes the input through (delayed, DC blocked)");
    }

    //==========================================================================
    // Mono and extreme settings stay finite.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::shift, 2000.0f);
        setParameterValue (processor, ParamIDs::offset, 500.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 3000.0, sampleRate);
        processAll (processor, buffer);

        check (isFinite (buffer), "mono, maximum shift and +24 dB stay finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) > 0.0f,
               "mono input still produces output");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstFrequencyShifterAudioProcessor source;
        setParameterValue (source, ParamIDs::shift, 350.0f);
        setParameterValue (source, ParamIDs::offset, -120.0f);
        setParameterValue (source, ParamIDs::mix, 40.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstFrequencyShifterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        // getRawParameterValue() returns the real value, not the 0..1 normalised
        // value, so compare against the parameter's own units.
        const auto value = [&restored] (const char* id)
        {
            return restored.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (value (ParamIDs::shift) - 350.0f) < 0.01f, "state restores Shift");
        check (std::abs (value (ParamIDs::offset) + 120.0f) < 0.01f, "state restores Offset");
        check (std::abs (value (ParamIDs::mix) - 40.0f) < 0.01f, "state restores Mix");
        check (std::abs (value (ParamIDs::output) + 3.0f) < 0.01f, "state restores Output");
    }

    //==========================================================================
    // The editor builds and owns one slider per parameter plus the bypass.
    {
        MyFirstFrequencyShifterAudioProcessor processor;
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            int sliders = 0;
            int toggles = 0;

            for (int i = 0; i < editor->getNumChildComponents(); ++i)
            {
                auto* child = editor->getChildComponent (i);

                if (dynamic_cast<juce::Slider*> (child) != nullptr)
                    ++sliders;

                if (dynamic_cast<juce::ToggleButton*> (child) != nullptr)
                    ++toggles;
            }

            check (sliders == 4, "the editor has a knob per continuous parameter");
            check (toggles == 1, "the editor has a bypass button");
        }
    }

    return report();
}
