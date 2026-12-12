// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <functional>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    int samples (double seconds) { return (int) (seconds * sampleRate); }

    void setParameterValue (MyFirstMultibandTransientShaperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandTransientShaperAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMultibandTransientShaperAudioProcessor& processor,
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

    /** Lets the parameter smoothers reach their targets before a measurement,
        without moving the detectors away from silence. */
    void settle (MyFirstMultibandTransientShaperAudioProcessor& processor)
    {
        juce::AudioBuffer<float> silence (2, samples (0.3));
        silence.clear();
        processAll (processor, silence);
    }

    /** Silence, then a sine burst of `length` seconds starting at `start`. */
    juce::AudioBuffer<float> makeBurst (double frequency, double totalSeconds,
                                        double start, double length, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, samples (totalSeconds));
        buffer.clear();

        const auto first = samples (start);
        const auto count = samples (length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < count && first + i < buffer.getNumSamples(); ++i)
                data[first + i] = (float) (amplitude * std::sin (increment * i));
        }

        return buffer;
    }

    /** Mean square of one channel between two times, in seconds. */
    double energy (const juce::AudioBuffer<float>& buffer, double from, double to)
    {
        const auto first = juce::jmax (0, samples (from));
        const auto last = juce::jmin (buffer.getNumSamples(), samples (to));

        if (last <= first)
            return 0.0;

        const auto* data = buffer.getReadPointer (0);

        double sum = 0.0;

        for (int i = first; i < last; ++i)
            sum += (double) data[i] * (double) data[i];

        return sum / (double) (last - first);
    }

    double peakMagnitude (const juce::AudioBuffer<float>& buffer, double from, double to)
    {
        const auto first = juce::jmax (0, samples (from));
        const auto last = juce::jmin (buffer.getNumSamples(), samples (to));

        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* data = buffer.getReadPointer (channel);

            for (int i = first; i < last; ++i)
                peak = juce::jmax (peak, std::abs (data[i]));
        }

        return (double) peak;
    }

    /** Runs one scenario on a fresh processor and returns the processed buffer. */
    juce::AudioBuffer<float> runScenario (const juce::AudioBuffer<float>& input,
                                          const std::function<void (MyFirstMultibandTransientShaperAudioProcessor&)>& configure)
    {
        MyFirstMultibandTransientShaperAudioProcessor processor;
        prepare (processor);
        configure (processor);
        settle (processor);

        auto output = input;
        processAll (processor, output);

        return output;
    }
}

int main()
{
    const auto neutral = [] (MyFirstMultibandTransientShaperAudioProcessor&) {};

    // -----------------------------------------------------------------------
    // The shaper is sample-aligned and reports no latency.
    {
        MyFirstMultibandTransientShaperAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == 0,
               "the shaper reports no latency");
        check (processor.getTailLengthSeconds() <= 0.0,
               "the shaper reports no tail");
    }

    // -----------------------------------------------------------------------
    // The parameter bypass and the host bypass are both exactly transparent.
    {
        auto input = makeBurst (440.0, 0.4, 0.05, 0.25, 0.4f);
        auto reference = input;

        auto output = runScenario (input,
                                   [] (auto& processor)
                                   {
                                       setParameterValue (processor, ParamIDs::mix, 0.0f);
                                       setParameterValue (processor, ParamIDs::lowAttack, 100.0f);
                                   });

        check (buffersMatch (reference, output, 1.0e-7f),
               "mix at 0 % leaves the signal sample-identical");

        MyFirstMultibandTransientShaperAudioProcessor processor;
        prepare (processor);

        auto hostBypassed = input;
        processAll (processor, hostBypassed, true);

        check (buffersMatch (reference, hostBypassed, 1.0e-7f),
               "processBlockBypassed() leaves the signal sample-identical");
    }

    // -----------------------------------------------------------------------
    // With every band at zero the crossover is magnitude flat, so a steady
    // tone keeps its level.
    {
        auto input = makeBurst (1000.0, 0.5, 0.1, 0.3, 0.5f);
        auto output = runScenario (input, neutral);

        const auto before = energy (input, 0.2, 0.4);
        const auto after = energy (output, 0.2, 0.4);

        check (before > 0.0 && std::abs (after / before - 1.0) < 0.01,
               "zero shaping keeps a 1 kHz tone within 1 % (crossover sums flat)");
    }

    // -----------------------------------------------------------------------
    // The low attack lifts the onset of a low burst.
    {
        auto input = makeBurst (90.0, 0.5, 0.1, 0.15, 0.5f);

        auto plain = runScenario (input, neutral);
        auto boosted = runScenario (input,
                                    [] (auto& processor)
                                    {
                                        setParameterValue (processor, ParamIDs::lowAttack, 100.0f);
                                    });

        const auto plainOnset = peakMagnitude (plain, 0.1, 0.14);
        const auto boostedOnset = peakMagnitude (boosted, 0.1, 0.14);

        check (boostedOnset > plainOnset * 1.3,
               "low attack +100 % lifts a 90 Hz onset by more than 1.3x");
    }

    // -----------------------------------------------------------------------
    // The high attack cut softens the onset of a high burst.
    {
        auto input = makeBurst (8000.0, 0.5, 0.1, 0.15, 0.4f);

        auto plain = runScenario (input, neutral);
        auto cut = runScenario (input,
                                [] (auto& processor)
                                {
                                    setParameterValue (processor, ParamIDs::highAttack, -100.0f);
                                });

        const auto plainOnset = peakMagnitude (plain, 0.1, 0.14);
        const auto cutOnset = peakMagnitude (cut, 0.1, 0.14);

        check (cutOnset < plainOnset * 0.75,
               "high attack -100 % softens an 8 kHz onset by more than 25 %");
    }

    // -----------------------------------------------------------------------
    // The bands are independent: low shaping must not move a high tone.
    {
        auto input = makeBurst (8000.0, 0.5, 0.1, 0.3, 0.4f);

        auto plain = runScenario (input, neutral);
        auto shapedLow = runScenario (input,
                                      [] (auto& processor)
                                      {
                                          setParameterValue (processor, ParamIDs::lowAttack, 100.0f);
                                          setParameterValue (processor, ParamIDs::lowSustain, 100.0f);
                                      });

        const auto plainEnergy = energy (plain, 0.2, 0.4);
        const auto shapedEnergy = energy (shapedLow, 0.2, 0.4);

        check (plainEnergy > 0.0 && std::abs (shapedEnergy / plainEnergy - 1.0) < 0.02,
               "low-band shaping leaves an 8 kHz tone within 2 %");
    }

    // -----------------------------------------------------------------------
    // Extreme settings stay finite (no NaN, no runaway).
    {
        auto input = makeBurst (120.0, 0.5, 0.1, 0.3, 0.9f);

        auto output = runScenario (input,
                                   [] (auto& processor)
                                   {
                                       setParameterValue (processor, ParamIDs::lowAttack, 100.0f);
                                       setParameterValue (processor, ParamIDs::lowSustain, -100.0f);
                                       setParameterValue (processor, ParamIDs::midAttack, 100.0f);
                                       setParameterValue (processor, ParamIDs::midSustain, -100.0f);
                                       setParameterValue (processor, ParamIDs::highAttack, -100.0f);
                                       setParameterValue (processor, ParamIDs::highSustain, 100.0f);
                                       setParameterValue (processor, ParamIDs::output, 24.0f);
                                   });

        auto finite = true;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
            for (int i = 0; i < output.getNumSamples(); ++i)
                finite = finite && std::isfinite (output.getSample (channel, i));

        check (finite, "extreme settings produce finite output");
        // Input peak * the +24 dB shaping clamp * the +24 dB output clamp.
        const auto bound = 0.9 * 16.0 * 16.0 * 1.1;

        check (peakMagnitude (output, 0.0, 0.5) < bound,
               "extreme settings stay inside the +24 dB clamps");
    }

    // -----------------------------------------------------------------------
    // A mono buffer runs the same path without a second channel.
    {
        MyFirstMultibandTransientShaperAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        setParameterValue (processor, ParamIDs::midAttack, 100.0f);

        juce::AudioBuffer<float> mono (1, samples (0.3));
        mono.clear();

        juce::AudioBuffer<float> burst (1, samples (0.3));
        burst.clear();

        for (int i = 0; i < burst.getNumSamples(); ++i)
            burst.setSample (0, i, 0.5f * std::sin (0.1f * (float) i));

        processAll (processor, burst);

        auto finite = true;

        for (int i = 0; i < burst.getNumSamples(); ++i)
            finite = finite && std::isfinite (burst.getSample (0, i));

        check (finite, "a mono layout processes without a second channel");
    }

    // -----------------------------------------------------------------------
    // The editor can be created and resized by the host at any time.
    {
        MyFirstMultibandTransientShaperAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

        check (editor != nullptr, "the processor creates an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 400);
            check (editor->getWidth() == 700 && editor->getHeight() == 400,
                   "the editor accepts a host resize");
        }
    }

    return report();
}
