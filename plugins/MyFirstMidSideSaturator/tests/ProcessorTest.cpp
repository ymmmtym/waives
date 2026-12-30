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

    void setParameterValue (MyFirstMidSideSaturatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideSaturatorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMidSideSaturatorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeMonoSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.clear (1, 0, buffer.getNumSamples());
        return buffer;
    }

    juce::AudioBuffer<float> makeOutOfPhaseSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = (double) buffer.getSample (channel, i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) buffer.getNumSamples());
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        return juce::Decibels::gainToDecibels (rms (buffer, channel), -120.0);
    }

    float peak (const juce::AudioBuffer<float>& buffer, int channel)
    {
        auto maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum, std::abs (buffer.getSample (channel, i)));

        return maximum;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }
}

int main()
{
    //==========================================================================
    // Defaults: a fresh instance must be bit-transparent.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry), "default settings are bit-transparent");
    }

    //==========================================================================
    // Mix at 0 % is transparent even with both drives at maximum.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 24.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeOutOfPhaseSine (440.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry), "mix at 0 % bypasses the shaper exactly");
    }

    //==========================================================================
    // A mono source has no side signal, so side drive alone cannot change it.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::sideDrive, 24.0f);
        prepare (processor);

        auto buffer = makeMonoSine (220.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "side drive leaves a mono (zero side) signal untouched");
    }

    //==========================================================================
    // Mid drive on the same mono source shapes it and keeps it mono.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 12.0f);
        prepare (processor);

        auto buffer = makeMonoSine (220.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (! buffersMatch (buffer, dry, 1.0e-4f), "mid drive adds harmonics to a mono signal");
        check (approxEqual (buffer.getSample (0, 500), buffer.getSample (1, 500), 1.0e-6f),
               "mid drive keeps a mono signal mono");
        check (peak (buffer, 0) <= peak (dry, 0) + 1.0e-6f,
               "the shaper never raises the peak of a sine");
        check (isFinite (buffer), "mid drive produces finite output");
    }

    //==========================================================================
    // An out-of-phase source has no mid, so mid drive alone cannot change it.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 24.0f);
        prepare (processor);

        auto buffer = makeOutOfPhaseSine (220.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "mid drive leaves an out-of-phase (zero mid) signal untouched");
    }

    //==========================================================================
    // Side drive on an out-of-phase source shapes the side only, so the two
    // channels stay exact mirrors of each other.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::sideDrive, 12.0f);
        prepare (processor);

        auto buffer = makeOutOfPhaseSine (220.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (! buffersMatch (buffer, dry, 1.0e-4f), "side drive adds harmonics to the side signal");

        auto mirrored = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            mirrored = mirrored && approxEqual (buffer.getSample (0, i),
                                                -buffer.getSample (1, i), 1.0e-6f);

        check (mirrored, "side drive keeps an out-of-phase signal out of phase");
    }

    //==========================================================================
    // Equal drives on a hard-panned source keep it hard-panned.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 12.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 12.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (330.0, 0.2);
        processAll (processor, buffer);

        check (peak (buffer, 1) < 1.0e-6f, "equal mid and side drive preserves a hard-panned source");
    }

    //==========================================================================
    // The small-signal slope stays at unity: a quiet tone passes at its level
    // even with drive engaged, so the drive only bends the peaks.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 12.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 12.0f);
        prepare (processor);

        auto buffer = makeMonoSine (1000.0, 0.2, 0.01f);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (std::abs (rmsDb (buffer, 0) - rmsDb (dry, 0)) < 0.05,
               "a -40 dBFS tone keeps its level with 12 dB of drive");
    }

    //==========================================================================
    // Output trim scales the result and nothing else.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeMonoSine (440.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (std::abs ((rmsDb (buffer, 0) - rmsDb (dry, 0)) + 6.0) < 0.01,
               "output trim applies exactly -6 dB");
    }

    //==========================================================================
    // Full scale at maximum drive stays bounded and finite.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 24.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 24.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (110.0, 0.1, 1.0f);
        processAll (processor, buffer);

        check (isFinite (buffer), "full-scale input at maximum drive stays finite");
        check (peak (buffer, 0) <= 1.0f, "full-scale input at maximum drive never exceeds 0 dBFS");
        check (peak (buffer, 0) < 0.5f, "maximum drive visibly reduces the peak of a full-scale sine");
    }

    //==========================================================================
    // Bypass, both through the parameter and through the host path.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 18.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry), "the bypass parameter is bit-transparent");
    }

    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 18.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.2);
        const auto dry = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, dry), "processBlockBypassed is bit-transparent");
    }

    //==========================================================================
    // Mono buses are supported and only the mid path acts on them.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 12.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.1));
        fillWithSine (buffer, 220.0, sampleRate);

        processAll (processor, buffer);

        check (isFinite (buffer), "a mono buffer is processed without NaN");
        check (peak (buffer, 0) > 0.0f, "a mono buffer still produces output");
    }

    //==========================================================================
    // State round-trip keeps every parameter.
    {
        MyFirstMidSideSaturatorAudioProcessor source;
        setParameterValue (source, ParamIDs::midDrive, 9.5f);
        setParameterValue (source, ParamIDs::sideDrive, 3.5f);
        setParameterValue (source, ParamIDs::mix, 40.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstMidSideSaturatorAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* apvts = &restored.getValueTreeState();

        check (std::abs (apvts->getRawParameterValue (ParamIDs::midDrive)->load() - 9.5f) < 1.0e-4f,
               "state round-trip restores the mid drive");
        check (std::abs (apvts->getRawParameterValue (ParamIDs::sideDrive)->load() - 3.5f) < 1.0e-4f,
               "state round-trip restores the side drive");
        check (std::abs (apvts->getRawParameterValue (ParamIDs::mix)->load() - 40.0f) < 1.0e-4f,
               "state round-trip restores the mix");
        check (std::abs (apvts->getRawParameterValue (ParamIDs::output)->load() + 3.0f) < 1.0e-4f,
               "state round-trip restores the output trim");
    }

    //==========================================================================
    // The default layout is stereo in / stereo out.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;

        const auto stereo = makeLayout (juce::AudioChannelSet::stereo(),
                                        juce::AudioChannelSet::stereo());
        const auto mono = makeLayout (juce::AudioChannelSet::mono(),
                                      juce::AudioChannelSet::mono());

        check (processor.isBusesLayoutSupported (stereo), "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (mono), "mono in / mono out is supported");
    }

    return report();
}
