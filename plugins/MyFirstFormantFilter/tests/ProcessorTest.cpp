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

    struct Settings
    {
        float vowel     = 0.0f;    // 0 = A .. 4 = U
        float shift     = 100.0f;  // %
        float resonance = 100.0f;  // %
        float mix       = 100.0f;  // %
        float output    = 0.0f;    // dB
    };

    void setParameterValue (MyFirstFormantFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void applySettings (MyFirstFormantFilterAudioProcessor& processor, const Settings& settings)
    {
        setParameterValue (processor, ParamIDs::vowel,     settings.vowel);
        setParameterValue (processor, ParamIDs::shift,     settings.shift);
        setParameterValue (processor, ParamIDs::resonance, settings.resonance);
        setParameterValue (processor, ParamIDs::mix,       settings.mix);
        setParameterValue (processor, ParamIDs::output,    settings.output);
    }

    void prepare (MyFirstFormantFilterAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFormantFilterAudioProcessor& processor,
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
                                       int channels = 2, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeNoise (double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        waives::dsp::Noise noise;

        for (int channel = 0; channel < 2; ++channel)
        {
            noise.seed ((std::uint32_t) (channel + 1) * 7919u);
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * noise.next();
        }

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

    // The second half of the buffer, past the filters' start-up transient.
    int steadyStart (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() / 2;
    }

    double measureGainDb (const Settings& settings, double frequency, int channels = 2)
    {
        MyFirstFormantFilterAudioProcessor processor;
        applySettings (processor, settings);
        prepare (processor, channels);

        auto buffer = makeSine (frequency, 1.0, channels);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;

        return rmsDb (buffer, 0, start, length) - rmsDb (reference, 0, start, length);
    }
}

//==============================================================================
int main()
{
    const Settings neutral; // vowel A, unity shift/resonance, full mix

    // -----------------------------------------------------------------------
    // Mix 0 % and both bypass paths must be bit-exact passthrough.
    {
        MyFirstFormantFilterAudioProcessor processor;
        Settings settings = neutral;
        settings.mix = 0.0f;
        applySettings (processor, settings);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "mix 0 % is a bit-exact passthrough");

    }

    {
        MyFirstFormantFilterAudioProcessor processor;
        applySettings (processor, neutral);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (! buffersMatch (buffer, reference, 1.0e-3f),
               "the formant bank changes the signal at mix 100 %");
    }

    {
        MyFirstFormantFilterAudioProcessor processor;
        applySettings (processor, neutral);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "the bypass parameter is a bit-exact passthrough");
    }

    {
        MyFirstFormantFilterAudioProcessor processor;
        applySettings (processor, neutral);
        prepare (processor);

        // The 20 ms crossfade has to finish before the output is exact.
        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup, true);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 0.0f),
               "processBlockBypassed() is a bit-exact passthrough");
    }

    // -----------------------------------------------------------------------
    // Each vowel puts its F1 at roughly unity gain.
    {
        const auto gainA = measureGainDb (neutral, 730.0);
        check (gainA > -3.0 && gainA < 3.0,
               "vowel A passes its F1 (730 Hz) at unity gain");

        Settings vowelU;
        vowelU.vowel = 4.0f;
        const auto gainU = measureGainDb (vowelU, 300.0);
        check (gainU > -3.0 && gainU < 3.0,
               "vowel U passes its F1 (300 Hz) at unity gain");
    }

    // Morphing from A to I must move the first formant away from 730 Hz.
    {
        Settings vowelI;
        vowelI.vowel = 2.0f;

        const auto gainA = measureGainDb (neutral, 730.0);
        const auto gainI = measureGainDb (vowelI, 730.0);

        check (gainA - gainI > 6.0,
               "morphing A -> I drops the 730 Hz formant by more than 6 dB");
    }

    // Between the formants the bank must reject.
    {
        Settings vowelI;
        vowelI.vowel = 2.0f;

        const auto gain = measureGainDb (vowelI, 1000.0);
        check (gain < -12.0,
               "vowel I rejects 1 kHz, which sits between F1 and F2");
    }

    // -----------------------------------------------------------------------
    // Shift moves the formant set.
    {
        Settings shifted = neutral;
        shifted.shift = 200.0f;

        const auto gainShifted = measureGainDb (shifted, 1460.0);
        const auto gainNormal  = measureGainDb (neutral, 1460.0);

        check (gainShifted - gainNormal > 6.0,
               "shift 200 % moves the A formant set up to 1460 Hz");
    }

    // Resonance narrows the bands.
    {
        Settings wide = neutral;
        wide.resonance = 50.0f;

        Settings narrow = neutral;
        narrow.resonance = 300.0f;

        const auto gainWide   = measureGainDb (wide, 1000.0);
        const auto gainNarrow = measureGainDb (narrow, 1000.0);

        check (gainNarrow < gainWide - 2.0,
               "higher resonance rejects more of the 1 kHz gap");
    }

    // -----------------------------------------------------------------------
    // Output trim only touches the wet path.
    {
        Settings trimmed = neutral;
        trimmed.output = -6.0f;

        const auto gainTrimmed = measureGainDb (trimmed, 730.0);
        const auto gainPlain   = measureGainDb (neutral, 730.0);

        check (std::abs ((gainPlain - gainTrimmed) - 6.0) < 0.5,
               "output trim lowers the wet path by exactly 6 dB");
    }

    // -----------------------------------------------------------------------
    // Extreme settings stay finite and do not run away.
    {
        MyFirstFormantFilterAudioProcessor processor;
        Settings extreme;
        extreme.vowel = 4.0f;
        extreme.shift = 200.0f;
        extreme.resonance = 300.0f;
        extreme.mix = 100.0f;
        extreme.output = 12.0f;
        applySettings (processor, extreme);
        prepare (processor);

        auto buffer = makeNoise (1.0, 0.5f);
        processAll (processor, buffer);

        float peak = 0.0f;
        bool finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (! std::isfinite (samples[i]))
                    finite = false;

                peak = juce::jmax (peak, std::abs (samples[i]));
            }
        }

        check (finite, "extreme settings keep the output finite");
        check (peak < 100.0f, "extreme settings do not make the bank run away");
    }

    // -----------------------------------------------------------------------
    // Mono in / mono out works and is tuned the same way.
    {
        const auto gainMono = measureGainDb (neutral, 730.0, 1);
        check (gainMono > -3.0 && gainMono < 3.0,
               "mono processing passes the A formant at unity gain");
    }

    // -----------------------------------------------------------------------
    // State round-trips through the saved session.
    {
        MyFirstFormantFilterAudioProcessor processor;
        Settings settings;
        settings.vowel = 3.2f;
        settings.shift = 140.0f;
        settings.resonance = 180.0f;
        settings.mix = 65.0f;
        settings.output = -4.5f;
        applySettings (processor, settings);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstFormantFilterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* vowel = restored.getValueTreeState().getRawParameterValue (ParamIDs::vowel);
        auto* shift = restored.getValueTreeState().getRawParameterValue (ParamIDs::shift);
        auto* mix   = restored.getValueTreeState().getRawParameterValue (ParamIDs::mix);

        check (approxEqual (vowel->load(), 3.2f, 0.01f)
                   && approxEqual (shift->load(), 140.0f, 0.1f)
                   && approxEqual (mix->load(), 65.0f, 0.1f),
               "parameter state survives a save/restore round trip");
    }

    return report();
}
