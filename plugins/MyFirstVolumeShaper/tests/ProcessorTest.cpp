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

    // 120 BPM and a 1/4 cycle: one cycle is 1 beat = 0.5 s = 24000 samples.
    constexpr int cycleSamples = 24000;

    /** A play head that reports a fixed position, so a single block lands at a
        known point in the bar. */
    class FixedPlayHead final : public juce::AudioPlayHead
    {
    public:
        void set (double newBpm, double newPpq)
        {
            bpm = newBpm;
            ppq = newPpq;
        }

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            info.setPpqPosition (ppq);
            info.setIsPlaying (true);
            return info;
        }

    private:
        double bpm = 120.0;
        double ppq = 0.0;
    };

    void setParameterValue (MyFirstVolumeShaperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVolumeShaperAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstVolumeShaperAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, 440.0, sampleRate);

        if (amplitude != 1.0f)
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

    float peakOf (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getMagnitude (0, buffer.getNumSamples());
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // The envelope is a gain, so the plug-in adds no latency and bypass cannot
    // move the track.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        prepare (processor);
        check (processor.getLatencySamples() == 0, "no reported latency");
    }

    //==========================================================================
    // Depth 0 % has to be a true identity, not merely close.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "depth 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even while the envelope is running.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // Host bypass: the default implementation is overridden, and it must end up
    // as the untouched input once the crossfade has finished.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor);

        auto warmup = makeSine (0.2);
        processAll (processor, warmup, true);

        auto buffer = makeSine (0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "processBlockBypassed returns the dry input");
    }

    //==========================================================================
    // Duck: full depth dips at the start of the cycle and recovers by the end.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1.0);
        processAll (processor, buffer);

        const auto dip = rmsDb (buffer, 0, 0, 480);                       // first 10 ms
        const auto recovered = rmsDb (buffer, 0, cycleSamples - 480, 480); // last 10 ms

        check (dip < -16.0, "the gain dips hard at the start of the cycle");
        check (recovered > -10.5, "the gain is back at unity by the end of the cycle");
        check (recovered - dip > 7.0, "duck recovers by more than 7 dB inside one cycle");
    }

    //==========================================================================
    // Depth scales the dip: 100 % is deeper than 50 % at the same point.
    {
        MyFirstVolumeShaperAudioProcessor halfDepth;
        setParameterValue (halfDepth, ParamIDs::depth, 50.0f);
        prepare (halfDepth);

        auto half = makeSine (1.0);
        processAll (halfDepth, half);

        MyFirstVolumeShaperAudioProcessor fullDepth;
        setParameterValue (fullDepth, ParamIDs::depth, 100.0f);
        prepare (fullDepth);

        auto full = makeSine (1.0);
        processAll (fullDepth, full);

        const auto halfDb = rmsDb (half, 0, 0, 3000);   // first 62 ms
        const auto fullDb = rmsDb (full, 0, 0, 3000);

        check (fullDb < halfDb - 5.0, "depth 100 % dips at least 5 dB deeper than 50 %");
    }

    //==========================================================================
    // Curve changes the recovery: a high curve climbs later than a low one.
    {
        MyFirstVolumeShaperAudioProcessor early;
        setParameterValue (early, ParamIDs::shape, 1.0f);   // Ramp
        setParameterValue (early, ParamIDs::curve, 0.0f);
        prepare (early);

        auto earlyBuffer = makeSine (1.0);
        processAll (early, earlyBuffer);

        MyFirstVolumeShaperAudioProcessor late;
        setParameterValue (late, ParamIDs::shape, 1.0f);
        setParameterValue (late, ParamIDs::curve, 100.0f);
        prepare (late);

        auto lateBuffer = makeSine (1.0);
        processAll (late, lateBuffer);

        const auto earlyDb = rmsDb (earlyBuffer, 0, 0, cycleSamples / 4);
        const auto lateDb = rmsDb (lateBuffer, 0, 0, cycleSamples / 4);

        check (lateDb < earlyDb - 10.0, "curve 100 % recovers more slowly than curve 0 %");
    }

    //==========================================================================
    // Offset moves the dip inside the cycle instead of adding a second one.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::offset, 50.0f);
        prepare (processor);

        auto buffer = makeSine (1.0);
        processAll (processor, buffer);

        const auto start = rmsDb (buffer, 0, 0, 480);                       // 0 ms
        const auto middle = rmsDb (buffer, 0, cycleSamples / 2, 480);       // 250 ms

        check (start > -13.0, "offset 50 % leaves the cycle start near unity");
        check (middle < -16.0, "offset 50 % puts the dip in the middle of the cycle");
    }

    //==========================================================================
    // Tempo sync: with a 1 bar cycle at 120 BPM the dip sits on the downbeat,
    // and a position late in the bar is back at unity.
    {
        FixedPlayHead playHead;

        MyFirstVolumeShaperAudioProcessor onBeat;
        setParameterValue (onBeat, ParamIDs::rate, 2.0f);   // 1 Bar = 4 beats
        setParameterValue (onBeat, ParamIDs::depth, 100.0f);
        onBeat.setPlayHead (&playHead);
        prepare (onBeat);

        playHead.set (120.0, 0.0);
        auto beatBuffer = makeSine (0.1);
        processAll (onBeat, beatBuffer);

        MyFirstVolumeShaperAudioProcessor lateInBar;
        setParameterValue (lateInBar, ParamIDs::rate, 2.0f);
        setParameterValue (lateInBar, ParamIDs::depth, 100.0f);
        lateInBar.setPlayHead (&playHead);
        prepare (lateInBar);

        playHead.set (120.0, 3.9);
        auto lateBuffer = makeSine (0.1);
        processAll (lateInBar, lateBuffer);

        const auto downbeatDb = rmsDb (beatBuffer, 0, 0, 4800);
        const auto tailDb = rmsDb (lateBuffer, 0, 0, 4800);

        check (downbeatDb < -20.0, "the dip lands on the downbeat of the bar");
        check (tailDb > -15.0, "the end of the bar is back near unity");
    }

    //==========================================================================
    // The gain is linked across channels, so a centred signal stays centred and
    // the plug-in never boosts.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1.0);
        const auto inputPeak = peakOf (buffer);

        processAll (processor, buffer);

        check (buffer.getNumChannels() == 2, "stereo buffer stays stereo");
        check (peakOf (buffer) <= inputPeak + 1.0e-6f, "the envelope never boosts above the input");

        bool channelsEqual = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! approxEqual (buffer.getSample (0, i), buffer.getSample (1, i), 1.0e-7f))
                channelsEqual = false;

        check (channelsEqual, "both channels receive the same gain");
    }

    //==========================================================================
    // Envelope shape: 0 at the top of the cycle, 1 at the end, and never
    // outside [1 - depth, 1].
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::curve, 100.0f);
        prepare (processor);

        check (processor.computeEnvelope (0.0f) < 1.0e-4f, "envelope starts at silence");
        check (std::abs (processor.computeEnvelope (1.0f) - 1.0f) < 1.0e-4f, "envelope ends at unity");

        bool inRange = true;

        for (int i = 0; i <= 100; ++i)
        {
            const auto value = processor.computeEnvelope ((float) i * 0.01f);

            if (value < -1.0e-6f || value > 1.0f + 1.0e-6f)
                inRange = false;
        }

        check (inRange, "envelope stays inside 0..1 for every phase");
    }

    //==========================================================================
    // Extreme settings stay finite.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::rate, 4.0f);     // 4 bars
        setParameterValue (processor, ParamIDs::shape, 2.0f);    // Swell
        setParameterValue (processor, ParamIDs::curve, 100.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::smooth, 50.0f);
        prepare (processor);

        auto buffer = makeSine (2.0);
        processAll (processor, buffer);

        check (isFinite (buffer), "extreme settings produce no NaN or infinity");
    }

    //==========================================================================
    // The state survives a save / load round trip.
    {
        MyFirstVolumeShaperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 30.0f);
        setParameterValue (processor, ParamIDs::rate, 3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstVolumeShaperAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::depth)->load()
                         - 30.0f) < 0.01f,
               "depth survives a state round trip");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::rate)->load()
                         - 3.0f) < 0.01f,
               "rate survives a state round trip");
    }

    return report();
}
