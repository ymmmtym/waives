// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <limits>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstAutoSwellAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoSwellAudioProcessor& processor, int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoSwellAudioProcessor& processor,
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

    void processRange (MyFirstAutoSwellAudioProcessor& processor,
                       juce::AudioBuffer<float>& buffer,
                       int start,
                       int length)
    {
        juce::MidiBuffer midi;

        for (int offset = 0; offset < length; offset += blockSize)
        {
            const auto chunk = juce::jmin (blockSize, length - offset);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start + offset, chunk);
            processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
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

    /** RMS of the first channel over [start, end). */
    float rmsBetween (const juce::AudioBuffer<float>& buffer, int start, int end)
    {
        const auto* samples = buffer.getReadPointer (0);
        auto sum = 0.0;

        for (int i = start; i < end; ++i)
            sum += (double) samples[i] * (double) samples[i];

        return (float) std::sqrt (sum / (double) juce::jmax (1, end - start));
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (! std::isfinite (samples[i]))
                    return std::numeric_limits<float>::infinity();

                peak = juce::jmax (peak, std::abs (samples[i]));
            }
        }

        return peak;
    }
}

int main()
{
    //==========================================================================
    // Mix 0 %, bypass parameter and host bypass all return the input untouched.
    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % leaves the input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter leaves the input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstAutoSwellAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.3, 0.5f);
        const auto reference = buffer;

        // The bypass fade takes 20 ms, so compare after it has settled.
        processAll (processor, buffer, true);

        check (buffersMatchFrom (buffer, reference, 2000),
               "processBlockBypassed() is the identity");
        processor.releaseResources();
    }

    //==========================================================================
    // A sustained note swells in: the attack is attenuated and the steady part
    // is untouched.
    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::swell, 200.0f);
        setParameterValue (processor, ParamIDs::curve, 50.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto earlyWindow = (int) (sampleRate * 0.040);
        const auto dryEarlyRms = rmsBetween (reference, 0, earlyWindow);
        const auto wetEarlyRms = rmsBetween (buffer, 0, earlyWindow);

        check (wetEarlyRms < 0.5f * dryEarlyRms,
               "the attack is attenuated while the swell rises");

        // After the 200 ms swell the gain is exactly unity, so the tail is the
        // dry signal again.
        check (buffersMatchFrom (buffer, reference, (int) (sampleRate * 0.9)),
               "the signal is bit-exact once the swell has completed");

        check (processor.getSwellGain() > 0.9f,
               "the meter reports a near-unity swell gain");
        check (processor.getSwellGain() < 1.0e-6f,
               "reading the meter clears it");
        processor.releaseResources();
    }

    //==========================================================================
    // CURVE changes the swell shape, so moving it mid-swell has to ramp the
    // exponent; a jump from 0.25 to 4.0 cuts the gain in a single sample.
    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::swell, 300.0f);
        setParameterValue (processor, ParamIDs::curve, 0.0f);
        prepare (processor);

        auto buffer = makeSine (100.0, 0.8, 0.5f);
        const auto total = buffer.getNumSamples();
        // A quarter period after a 100 Hz zero crossing, so a gain step lands on
        // a peak instead of on silence.
        const auto sweepAt = (int) (sampleRate * 0.1) + 120;

        processRange (processor, buffer, 0, sweepAt);
        setParameterValue (processor, ParamIDs::curve, 100.0f);
        processRange (processor, buffer, sweepAt, total - sweepAt);

        auto maxStep = 0.0f;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 1; i < total; ++i)
                maxStep = juce::jmax (maxStep, std::abs (buffer.getSample (channel, i)
                                                         - buffer.getSample (channel, i - 1)));

        check (maxStep < 0.02f, "moving CURVE mid-swell ramps the gain instead of stepping it");
        processor.releaseResources();
    }

    //==========================================================================
    // Below the threshold the gate stays shut and nothing is let through.
    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.3, 0.001f);   // -60 dBFS, below -30 dB
        processAll (processor, buffer);

        check (peakMagnitude (buffer) < 1.0e-6f,
               "a signal below the threshold is muted");
        processor.releaseResources();
    }

    //==========================================================================
    // Curve changes how quickly the swell fills in: 0 % is ahead of 100 %.
    {
        auto measureCurve = [] (float curvePercent)
        {
            MyFirstAutoSwellAudioProcessor processor;
            setParameterValue (processor, ParamIDs::threshold, -30.0f);
            setParameterValue (processor, ParamIDs::swell, 200.0f);
            setParameterValue (processor, ParamIDs::curve, curvePercent);
            prepare (processor);

            auto buffer = makeSine (440.0, 0.5, 0.5f);
            processAll (processor, buffer);

            return rmsBetween (buffer, 0, (int) (sampleRate * 0.030));
        };

        const auto fastRms = measureCurve (0.0f);
        const auto slowRms = measureCurve (100.0f);

        check (fastRms > slowRms * 1.2f,
               "curve 0 % rises faster than curve 100 %");
    }

    //==========================================================================
    // Mono is supported and processBlockBypassed() still needs no channel
    // assumptions beyond the layout check.
    {
        MyFirstAutoSwellAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::swell, 100.0f);
        prepare (processor, 1);

        auto buffer = makeSine (440.0, 0.5, 0.3f, 1);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchFrom (buffer, reference, (int) (sampleRate * 0.4)),
               "mono input swells and then passes through");
        check (std::isfinite (peakMagnitude (buffer)), "mono output is finite");

        const auto mono   = makeLayout (juce::AudioChannelSet::mono(),
                                        juce::AudioChannelSet::mono());
        const auto mixed  = makeLayout (juce::AudioChannelSet::mono(),
                                        juce::AudioChannelSet::stereo());

        check (processor.isBusesLayoutSupported (mono), "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (mixed),
               "mismatched input / output layouts are rejected");
        processor.releaseResources();
    }

    //==========================================================================
    // State round-trips through the session blob.
    {
        MyFirstAutoSwellAudioProcessor source;
        setParameterValue (source, ParamIDs::threshold, -12.0f);
        setParameterValue (source, ParamIDs::swell, 500.0f);
        setParameterValue (source, ParamIDs::curve, 20.0f);
        setParameterValue (source, ParamIDs::mix, 30.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstAutoSwellAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto valueOf = [] (MyFirstAutoSwellAudioProcessor& processor, const char* id)
        {
            return processor.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (approxEqual (valueOf (restored, ParamIDs::threshold), -12.0f, 1.0e-3f),
               "threshold is restored");
        check (approxEqual (valueOf (restored, ParamIDs::swell), 500.0f, 0.5f),
               "swell time is restored");
        check (approxEqual (valueOf (restored, ParamIDs::curve), 20.0f, 1.0e-3f),
               "curve is restored");
        check (approxEqual (valueOf (restored, ParamIDs::mix), 30.0f, 1.0e-3f),
               "mix is restored");
        check (approxEqual (valueOf (restored, ParamIDs::output), -3.0f, 1.0e-3f),
               "output is restored");
    }

    //==========================================================================
    check (MyFirstAutoSwellAudioProcessor().getName() == "MyFirstAutoSwell",
           "the plugin reports its name");
    check (MyFirstAutoSwellAudioProcessor().hasEditor(),
           "the plugin has an editor");

    return report();
}
