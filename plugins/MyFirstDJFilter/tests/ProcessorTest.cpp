// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstDJFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDJFilterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDJFilterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeConstant (float value, double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), value,
                                               buffer.getNumSamples());

        return buffer;
    }

    float rmsOfTail (const juce::AudioBuffer<float>& buffer, int channel, double tailSeconds)
    {
        const auto start = buffer.getNumSamples() - (int) (sampleRate * tailSeconds);
        double sum = 0.0;

        for (int sample = start; sample < buffer.getNumSamples(); ++sample)
        {
            const auto value = (double) buffer.getSample (channel, sample);
            sum += value * value;
        }

        return (float) std::sqrt (sum / (double) (buffer.getNumSamples() - start));
    }

    float peakOfTail (const juce::AudioBuffer<float>& buffer, int channel, double tailSeconds)
    {
        const auto start = buffer.getNumSamples() - (int) (sampleRate * tailSeconds);
        auto peak = 0.0f;

        for (int sample = start; sample < buffer.getNumSamples(); ++sample)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, sample)));

        return peak;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
                if (! std::isfinite (buffer.getSample (channel, sample)))
                    return false;

        return true;
    }
}

int main()
{
    //==========================================================================
    {
        MyFirstDJFilterAudioProcessor processor;
        check (processor.getName() == "MyFirstDJFilter", "the plugin reports its own name");
        check (processor.getTailLengthSeconds() >= 0.0, "tail length is non-negative");
        check (processor.getLatencySamples() == 0, "the filter reports zero latency");

        for (const auto* id : { ParamIDs::sweep, ParamIDs::resonance, ParamIDs::slope,
                                ParamIDs::mix, ParamIDs::output, ParamIDs::bypass })
            check (processor.getValueTreeState().getParameter (id) != nullptr,
                   "every documented parameter ID exists");
    }

    //==========================================================================
    // The sweep mapping has to be monotonic on both halves, otherwise the knob
    // would reverse direction somewhere in its travel.
    {
        using namespace waives::djfilter;

        check (cutoffForSweep (-0.2) > cutoffForSweep (-0.6), "LP corner falls as the sweep turns left");
        check (cutoffForSweep (-0.6) > cutoffForSweep (-1.0), "LP corner keeps falling at the end of travel");
        check (cutoffForSweep (0.2) < cutoffForSweep (0.6), "HP corner rises as the sweep turns right");
        check (cutoffForSweep (0.6) < cutoffForSweep (1.0), "HP corner keeps rising at the end of travel");
        check (approxEqual ((float) cutoffForSweep (-1.0), 30.0f, 0.5f), "full-left corner is 30 Hz");
        check (approxEqual ((float) cutoffForSweep (1.0), 8000.0f, 5.0f), "full-right corner is 8 kHz");
    }

    //==========================================================================
    // Centre position: the identity filter must leave the signal untouched,
    // bit for bit, so the plugin can sit on a track doing nothing.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);

        auto input = makeSine (440.0, 0.5);
        auto buffer = input;
        processAll (processor, buffer);

        check (buffersMatch (input, buffer, 0.0f),
               "sweep at the centre is a bit-exact passthrough");
    }

    //==========================================================================
    // Full-left sweep is a low-pass at 30 Hz, so a 1 kHz tone should vanish.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, -100.0f);
        setParameterValue (processor, ParamIDs::resonance, 0.0f);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        check (isFinite (buffer), "the closed low-pass stays finite");
        check (rmsOfTail (buffer, 0, 0.4) < 0.005f,
               "a 1 kHz tone is removed by the fully closed low-pass");
    }

    //==========================================================================
    // Full-right sweep is a high-pass at 8 kHz, so a 200 Hz tone should vanish.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, 100.0f);
        setParameterValue (processor, ParamIDs::resonance, 0.0f);

        auto buffer = makeSine (200.0, 1.0);
        processAll (processor, buffer);

        check (isFinite (buffer), "the open high-pass stays finite");
        check (rmsOfTail (buffer, 0, 0.4) < 0.005f,
               "a 200 Hz tone is removed by the fully open high-pass");
    }

    //==========================================================================
    // DC is the cheapest way to prove which half of the sweep is which.
    {
        MyFirstDJFilterAudioProcessor lowPass;
        prepare (lowPass);
        setParameterValue (lowPass, ParamIDs::sweep, -50.0f);
        setParameterValue (lowPass, ParamIDs::resonance, 0.0f);

        auto lowPassed = makeConstant (0.5f, 1.0);
        processAll (lowPass, lowPassed);

        check (rmsOfTail (lowPassed, 0, 0.2) > 0.45f,
               "the left half of the sweep keeps DC");

        MyFirstDJFilterAudioProcessor highPass;
        prepare (highPass);
        setParameterValue (highPass, ParamIDs::sweep, 50.0f);
        setParameterValue (highPass, ParamIDs::resonance, 0.0f);

        auto highPassed = makeConstant (0.5f, 1.0);
        processAll (highPass, highPassed);

        check (rmsOfTail (highPassed, 0, 0.2) < 0.005f,
               "the right half of the sweep removes DC");
    }

    //==========================================================================
    // Resonance has to lift the corner, but not to the point of running away.
    {
        auto measure = [] (float resonance)
        {
            MyFirstDJFilterAudioProcessor processor;
            prepare (processor);
            setParameterValue (processor, ParamIDs::sweep, -60.0f);
            setParameterValue (processor, ParamIDs::slope, 0.0f);
            setParameterValue (processor, ParamIDs::resonance, resonance);

            auto buffer = makeSine (400.0, 1.0);
            processAll (processor, buffer);

            return std::make_pair (rmsOfTail (buffer, 0, 0.4), peakOfTail (buffer, 0, 0.4));
        };

        const auto flat = measure (0.0f);
        const auto resonant = measure (100.0f);

        check (resonant.first > flat.first * 2.5f,
               "resonance lifts the level at the corner");
        check (resonant.second < 4.0f,
               "maximum resonance stays bounded for a 0.5 amplitude input");
    }

    //==========================================================================
    // The 24 dB/oct slope has to reject the stop band harder than 12 dB/oct.
    {
        auto measure = [] (float slope)
        {
            MyFirstDJFilterAudioProcessor processor;
            prepare (processor);
            setParameterValue (processor, ParamIDs::sweep, -50.0f);
            setParameterValue (processor, ParamIDs::slope, slope);
            setParameterValue (processor, ParamIDs::resonance, 0.0f);

            auto buffer = makeSine (4000.0, 1.0);
            processAll (processor, buffer);

            return rmsOfTail (buffer, 0, 0.4);
        };

        const auto gentle = measure (0.0f);
        const auto steep = measure (1.0f);

        check (gentle > 0.0f, "the 12 dB/oct filter passes some of the 4 kHz tone");
        check (steep < gentle * 0.25f, "the 24 dB/oct filter rejects the 4 kHz tone harder");
    }

    //==========================================================================
    // Output trim and mix are independent of the filter.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::output, -6.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        check (approxEqual (peakOfTail (buffer, 0, 0.2), 0.5f * 0.5012f, 0.002f),
               "the output trim scales by the decibel value");
    }

    {
        MyFirstDJFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::sweep, -100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto input = makeSine (1000.0, 0.5);
        auto buffer = input;
        processAll (processor, buffer);

        check (buffersMatch (input, buffer, 0.0f),
               "mix at 0 % is a bit-exact passthrough even with the filter closed");
    }

    //==========================================================================
    // Both bypass paths, and they are separate code: the parameter fades the
    // wet path, the host call forces the dry path.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, -100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto input = makeSine (1000.0, 0.5);
        auto buffer = input;
        processAll (processor, buffer);

        juce::AudioBuffer<float> tail (buffer.getArrayOfWritePointers(),
                                       buffer.getNumChannels(),
                                       buffer.getNumSamples() - blockSize, blockSize);
        juce::AudioBuffer<float> inputTail (input.getArrayOfWritePointers(),
                                            input.getNumChannels(),
                                            input.getNumSamples() - blockSize, blockSize);

        check (buffersMatch (inputTail, tail, 0.0f),
               "the bypass parameter returns an exact dry signal once the fade finishes");
    }

    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, -100.0f);

        // The first block fades the wet path out, so let it settle before
        // asking for an exact dry signal.
        auto warmUp = makeSine (1000.0, 0.5);
        processAll (processor, warmUp, true);

        auto input = makeSine (1000.0, 0.1);
        auto buffer = input;
        processAll (processor, buffer, true);

        check (buffersMatch (input, buffer, 0.0f),
               "processBlockBypassed is an exact passthrough");
    }

    //==========================================================================
    // One filter state per channel: a silent right channel must stay silent.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, -100.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        buffer.clear();

        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            buffer.setSample (0, sample, 0.5f * std::sin (2.0 * juce::MathConstants<double>::pi
                                                          * 500.0 * (double) sample / sampleRate));

        processAll (processor, buffer);

        auto rightPeak = 0.0f;

        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            rightPeak = juce::jmax (rightPeak, std::abs (buffer.getSample (1, sample)));

        check (rightPeak < 1.0e-12f, "a silent channel stays silent (no cross-channel state)");
        check (isFinite (buffer), "the left channel stays finite");
    }

    //==========================================================================
    // Worst case for the recursion: resonance and a closed corner at once.
    {
        MyFirstDJFilterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sweep, -100.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);
        setParameterValue (processor, ParamIDs::slope, 1.0f);

        auto buffer = makeSine (30.0, 2.0);
        processAll (processor, buffer);

        check (isFinite (buffer), "the resonant closed corner never produces NaN or Inf");
        check (peakOfTail (buffer, 0, 1.0) < 10.0f, "the resonant closed corner stays bounded");
    }

    //==========================================================================
    // Sessions have to round-trip the sweep, including its sign.
    {
        MyFirstDJFilterAudioProcessor source;
        prepare (source);
        setParameterValue (source, ParamIDs::sweep, -42.0f);
        setParameterValue (source, ParamIDs::resonance, 63.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstDJFilterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto readValue = [] (MyFirstDJFilterAudioProcessor& processor, const char* id)
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (approxEqual (readValue (restored, ParamIDs::sweep), -42.0f, 0.05f),
               "the saved sweep keeps its sign and value");
        check (approxEqual (readValue (restored, ParamIDs::resonance), 63.0f, 0.05f),
               "the saved resonance survives a round trip");
    }

    return report();
}
