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
    constexpr int latency = MyFirstSpectralFreezeAudioProcessor::latencySamples;

    void setParameterValue (MyFirstSpectralFreezeAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpectralFreezeAudioProcessor& processor,
                  int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpectralFreezeAudioProcessor& processor,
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
                                       float amplitude = 0.5f, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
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

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    /** True when `processed` is exactly `reference` delayed by the reported
        latency, with silence in front. */
    bool matchesDelayed (const juce::AudioBuffer<float>& reference,
                         const juce::AudioBuffer<float>& processed,
                         int delaySamples, float tolerance = 1.0e-9f, int from = 0)
    {
        if (reference.getNumChannels() != processed.getNumChannels()
            || reference.getNumSamples() != processed.getNumSamples())
            return false;

        for (int channel = 0; channel < reference.getNumChannels(); ++channel)
        {
            if (from == 0)
                for (int i = 0; i < delaySamples && i < processed.getNumSamples(); ++i)
                    if (std::abs (processed.getSample (channel, i)) > tolerance)
                        return false;

            for (int i = juce::jmax (delaySamples, from); i < reference.getNumSamples(); ++i)
            {
                const auto expected = reference.getSample (channel, i - delaySamples);
                const auto actual = processed.getSample (channel, i);

                if (! std::isfinite (actual) || std::abs (actual - expected) > tolerance)
                    return false;
            }
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // Freeze off, mix 100 %: the STFT resynthesis has to be the input delayed
    // by the reported latency, at the same level.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 0.0f);
        setParameterValue (processor, ParamIDs::blur, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        bool waveformOk = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = latency; i < buffer.getNumSamples(); ++i)
                if (std::abs (buffer.getSample (channel, i) - reference.getSample (channel, i - latency)) > 1.0e-5f)
                    waveformOk = false;

        check (processor.getLatencySamples() == latency,
               "the reported latency is fftSize - 1");
        check (waveformOk, "freeze off is a latency-compensated pass-through");
        check (std::abs (processor.getFreezeAmount()) < 1.0e-6f,
               "the freeze amount stays at zero while FREEZE is off");
    }

    //==========================================================================
    // Mix 0 % has to be a bit-exact delayed copy of the input, which is what
    // makes the control usable for parallel processing.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (matchesDelayed (reference, buffer, latency),
               "mix 0 % is a bit-exact delayed copy of the input");
    }

    //==========================================================================
    // The point of the plugin: engage FREEZE on a tone, then feed silence, and
    // the held spectrum keeps sounding.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 0.0f);
        setParameterValue (processor, ParamIDs::blur, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto tone = makeSine (997.0, 0.5, 0.5f);
        processAll (processor, tone);

        setParameterValue (processor, ParamIDs::freeze, 1.0f);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.5));
        silence.clear();
        processAll (processor, silence);

        const auto start = silence.getNumSamples() / 2;
        const auto length = silence.getNumSamples() - start;

        check (allFinite (silence), "the frozen output stays finite");
        check (rmsDb (silence, 0, start, length) > -20.0,
               "the frozen tone keeps sounding after the input goes silent");
        check (rmsDb (silence, 1, start, length) > -20.0,
               "both channels sustain the frozen tone");
        check (processor.getFreezeAmount() > 0.9f,
               "the freeze amount reaches 1 while FREEZE is held");
    }

    //==========================================================================
    // Releasing FREEZE must let the held spectrum go: with a silent input the
    // output has to fall back to silence.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto tone = makeSine (997.0, 0.3, 0.5f);
        processAll (processor, tone);

        setParameterValue (processor, ParamIDs::freeze, 1.0f);

        juce::AudioBuffer<float> frozen (2, (int) (sampleRate * 0.3));
        frozen.clear();
        processAll (processor, frozen);

        setParameterValue (processor, ParamIDs::freeze, 0.0f);

        juce::AudioBuffer<float> released (2, (int) (sampleRate * 0.5));
        released.clear();
        processAll (processor, released);

        const auto start = released.getNumSamples() / 2;
        const auto length = released.getNumSamples() - start;

        check (rmsDb (released, 0, start, length) < -80.0,
               "releasing FREEZE returns to the silent input");
    }

    //==========================================================================
    // BLUR smooths the held spectrum but must not change its level or make it
    // unstable.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 0.0f);
        setParameterValue (processor, ParamIDs::blur, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        auto tone = makeSine (997.0, 0.4, 0.5f);
        processAll (processor, tone);

        setParameterValue (processor, ParamIDs::freeze, 1.0f);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.4));
        silence.clear();
        processAll (processor, silence);

        const auto start = silence.getNumSamples() / 2;
        const auto length = silence.getNumSamples() - start;
        const auto level = rmsDb (silence, 0, start, length);

        check (allFinite (silence), "BLUR keeps the frozen output finite");
        check (level > -20.0 && level < 3.0,
               "BLUR holds the frozen tone at a sane level");
    }

    //==========================================================================
    // Both bypass routes pass the signal through with the same latency.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (997.0, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (matchesDelayed (reference, buffer, latency),
               "the bypass parameter passes the signal through at the same latency");

        MyFirstSpectralFreezeAudioProcessor hostProcessor;
        setParameterValue (hostProcessor, ParamIDs::freeze, 1.0f);
        setParameterValue (hostProcessor, ParamIDs::mix, 100.0f);
        setParameterValue (hostProcessor, ParamIDs::bypass, 0.0f);

        prepare (hostProcessor);

        auto hostBuffer = makeSine (997.0, 1.0, 0.5f);
        const auto hostReference = hostBuffer;

        processAll (hostProcessor, hostBuffer, true);

        // The host bypass crossfades to the dry signal over 20 ms, so compare
        // after the ramp.
        check (matchesDelayed (hostReference, hostBuffer, latency, 1.0e-9f,
                               (int) (0.1 * sampleRate)),
               "the host bypass passes the signal through at the same latency");
    }

    //==========================================================================
    // Mono has to work with the same latency and without NaNs.
    {
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, 1);

        auto buffer = makeSine (997.0, 0.5, 0.5f, 1);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (matchesDelayed (reference, buffer, latency, 1.0e-5f),
               "a mono signal passes through at the reported latency");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstSpectralFreezeAudioProcessor processor;

        for (const auto* id : { ParamIDs::blur, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.1f, 9.96f, 50.0f, 99.94f, 100.0f })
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
        MyFirstSpectralFreezeAudioProcessor processor;
        setParameterValue (processor, ParamIDs::freeze, 1.0f);
        setParameterValue (processor, ParamIDs::blur, 42.0f);
        setParameterValue (processor, ParamIDs::mix, 30.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstSpectralFreezeAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        check (std::abs (apvts.getRawParameterValue (ParamIDs::freeze)->load() - 1.0f) < 1.0e-6f,
               "FREEZE survives a state round-trip");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::blur)->load() - 42.0f) < 1.0e-3f,
               "BLUR survives a state round-trip");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::mix)->load() - 30.0f) < 1.0e-3f,
               "MIX survives a state round-trip");
    }

    return report();
}
