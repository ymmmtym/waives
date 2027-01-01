// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <limits>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Step lengths in samples at 48 kHz and 120 BPM (the fallback tempo):
    // 1/8 = 12000, 1/16 = 6000.

    // Hosts supply the tempo through the play head; a fixed one makes the
    // tempo-sync path testable without a transport.
    class FixedTempoPlayHead final : public juce::AudioPlayHead
    {
    public:
        explicit FixedTempoPlayHead (double tempoToReport) : tempo (tempoToReport) {}

        using PositionResult = decltype (std::declval<const juce::AudioPlayHead&>().getPosition());

        PositionResult getPosition() const override
        {
            PositionInfo info;
            info.setBpm (tempo);
            info.setIsPlaying (true);
            return info;
        }

    private:
        double tempo;
    };

    void setParameterValue (MyFirstFilterSequencerAudioProcessor& processor,
                            const juce::String& parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setAllSteps (MyFirstFilterSequencerAudioProcessor& processor, float percent)
    {
        for (int index = 0; index < ParamIDs::maxSteps; ++index)
            setParameterValue (processor, ParamIDs::stepID (index), percent);
    }

    void prepare (MyFirstFilterSequencerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFilterSequencerAudioProcessor& processor,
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

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        const auto count = juce::jmin (length, buffer.getNumSamples() - start);

        if (count <= 0)
            return 0.0;

        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < count; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (count * buffer.getNumChannels()));
    }

    // The bypass crossfade takes 20 ms, so the first block of a host bypass
    // still carries a little of the filtered signal.
    bool tailMatches (const juce::AudioBuffer<float>& a,
                      const juce::AudioBuffer<float>& b,
                      int from,
                      float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = from; i < a.getNumSamples(); ++i)
            {
                const auto left = a.getSample (channel, i);
                const auto right = b.getSample (channel, i);

                if (! std::isfinite (left) || std::abs (left - right) > tolerance)
                    return false;
            }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = std::abs (buffer.getSample (channel, i));

                if (! std::isfinite (value))
                    return std::numeric_limits<float>::infinity();

                peak = juce::jmax (peak, value);
            }

        return peak;
    }

    // Alternating pattern: even steps close the filter, odd steps open it, so a
    // level comparison against a sine reads the pattern back out of the audio.
    void setAlternatingPattern (MyFirstFilterSequencerAudioProcessor& processor)
    {
        for (int index = 0; index < ParamIDs::maxSteps; ++index)
            setParameterValue (processor, ParamIDs::stepID (index),
                               index % 2 == 0 ? 0.0f : 100.0f);
    }
}

//==============================================================================
int main()
{
    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter returns the input unchanged");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer, true);

        check (tailMatches (buffer, reference, 2048),
               "host bypass settles back to the input unchanged");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "a 0 % mix returns the input unchanged");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 0.0f);   // every step at 60 Hz
        setParameterValue (processor, ParamIDs::mode, 0.0f);
        prepare (processor);

        auto high = makeSine (6000.0, 0.4);
        const auto inputLevel = rms (high, 4800, 12000);
        processAll (processor, high);

        check (rms (high, 4800, 12000) < inputLevel * 0.05,
               "low pass mode removes a 6 kHz tone when the steps sit at 60 Hz");

        auto low = makeSine (50.0, 0.4);
        const auto lowInputLevel = rms (low, 4800, 12000);
        processAll (processor, low);

        check (rms (low, 4800, 12000) > lowInputLevel * 0.6,
               "low pass mode keeps a 50 Hz tone below the cutoff");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 100.0f);   // every step at 12 kHz
        setParameterValue (processor, ParamIDs::mode, 1.0f);
        prepare (processor);

        auto low = makeSine (100.0, 0.4);
        const auto inputLevel = rms (low, 4800, 12000);
        processAll (processor, low);

        check (rms (low, 4800, 12000) < inputLevel * 0.1,
               "high pass mode removes a 100 Hz tone when the steps sit at 12 kHz");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 50.0f);   // geometric centre of the range: 848 Hz
        setParameterValue (processor, ParamIDs::mode, 2.0f);
        prepare (processor);

        auto centre = makeSine (848.0, 0.4);
        const auto inputLevel = rms (centre, 4800, 12000);
        processAll (processor, centre);

        check (rms (centre, 4800, 12000) > inputLevel * 0.4,
               "band pass mode passes the tone at the step's centre frequency");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::steps, 1.0f);   // 8 steps
        setParameterValue (processor, ParamIDs::rate, 1.0f);    // 1/8 = 12000 samples
        setAlternatingPattern (processor);
        prepare (processor);

        auto buffer = makeSine (6000.0, 1.0);
        processAll (processor, buffer);

        const auto lowStep = rms (buffer, 1000, 10000);
        const auto highStep = rms (buffer, 13000, 10000);

        check (highStep > lowStep * 10.0,
               "the pattern alternates on the 1/8 grid (12000 samples at 120 BPM)");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::steps, 1.0f);   // 8 steps
        setParameterValue (processor, ParamIDs::rate, 2.0f);    // 1/16 = 6000 samples
        setAlternatingPattern (processor);
        prepare (processor);

        auto buffer = makeSine (6000.0, 1.0);
        processAll (processor, buffer);

        // The same window is still step 1 (closed) under the 1/8 clock, so this
        // only passes when the 1/16 rate really halves the step length.
        const auto lowStep = rms (buffer, 500, 5000);
        const auto highStep = rms (buffer, 6500, 5000);

        check (highStep > lowStep * 10.0,
               "the 1/16 rate halves the step length to 6000 samples");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::steps, 0.0f);   // 4 steps
        setParameterValue (processor, ParamIDs::rate, 2.0f);    // 1/16
        setParameterValue (processor, ParamIDs::step1, 0.0f);
        setParameterValue (processor, ParamIDs::step2, 100.0f);
        setParameterValue (processor, ParamIDs::step3, 0.0f);
        setParameterValue (processor, ParamIDs::step4, 0.0f);
        setParameterValue (processor, ParamIDs::step5, 100.0f);   // outside the loop
        prepare (processor);

        auto buffer = makeSine (6000.0, 0.7);
        processAll (processor, buffer);

        const auto secondStep = rms (buffer, 6500, 5000);
        // Step 5 would open the filter here; with four steps the loop is back
        // on step 1, so the window has to stay closed.
        const auto looped = rms (buffer, 25000, 4500);

        check (secondStep > looped * 10.0,
               "the loop stops after the number of steps the parameter asks for");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        FixedTempoPlayHead playHead { 240.0 };
        processor.setPlayHead (&playHead);

        setParameterValue (processor, ParamIDs::steps, 1.0f);   // 8 steps
        setParameterValue (processor, ParamIDs::rate, 1.0f);    // 1/8
        setAlternatingPattern (processor);
        prepare (processor);

        auto buffer = makeSine (6000.0, 1.0);
        processAll (processor, buffer);

        // 1/8 at 240 BPM is 6000 samples per step; the 120 BPM fallback would
        // leave this window on the closed first step.
        const auto lowStep = rms (buffer, 500, 5000);
        const auto highStep = rms (buffer, 6500, 5000);

        check (highStep > lowStep * 10.0,
               "the step length follows the host tempo, not the 120 BPM fallback");

        processor.setPlayHead (nullptr);
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::steps, 1.0f);   // 8 steps
        setParameterValue (processor, ParamIDs::rate, 2.0f);    // 1/16
        setAlternatingPattern (processor);
        prepare (processor);

        auto buffer = makeSine (6000.0, 1.0);
        processAll (processor, buffer);

        const auto step = processor.getActiveStep();
        check (step >= 0 && step < 8, "the running step stays inside the active loop");
        check (processor.getActiveStep() == step, "reading the step does not advance it");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 100.0f);
        setParameterValue (processor, ParamIDs::resonance, 100.0f);
        setParameterValue (processor, ParamIDs::drive, 100.0f);
        prepare (processor);

        auto buffer = makeSine (12000.0, 0.5, 0.5f);
        processAll (processor, buffer);

        const auto peak = peakMagnitude (buffer);
        check (std::isfinite (peak) && peak < 4.0f,
               "full resonance and drive stay finite and bounded");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor processor;
        setAllSteps (processor, 60.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.1));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.5f);
        processAll (processor, buffer);

        check (std::isfinite (peakMagnitude (buffer)),
               "mono in / mono out processes without blowing up");
        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                             juce::AudioChannelSet::mono())),
               "a mono layout is supported");
        check (! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                               juce::AudioChannelSet::mono())),
               "a stereo input with a mono output is rejected");
    }

    // -------------------------------------------------------------------------
    {
        MyFirstFilterSequencerAudioProcessor saved;
        setParameterValue (saved, ParamIDs::mix, 42.0f);
        setParameterValue (saved, ParamIDs::step3, 77.0f);

        juce::MemoryBlock state;
        saved.getStateInformation (state);

        MyFirstFilterSequencerAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto mix = restored.getValueTreeState().getRawParameterValue (ParamIDs::mix)->load();
        const auto step = restored.getValueTreeState().getRawParameterValue (ParamIDs::step3)->load();

        check (std::abs (mix - 42.0f) < 0.01f, "the mix survives a state round trip");
        check (std::abs (step - 77.0f) < 0.01f, "a step value survives a state round trip");
    }

    return report();
}
