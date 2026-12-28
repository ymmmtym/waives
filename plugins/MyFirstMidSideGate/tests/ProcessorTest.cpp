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

    void setParameterValue (MyFirstMidSideGateAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideGateAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMidSideGateAudioProcessor& processor,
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

    // Correlated (mid only) or anti-correlated (side only) sine.
    juce::AudioBuffer<float> makeComponent (bool sideComponent, double frequency,
                                           double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = left[i] * amplitude;
            left[i]  = value;
            right[i] = sideComponent ? -value : value;
        }

        return buffer;
    }

    // Mid source plus a quieter side source, i.e. a centred tone inside a wide
    // noise-like bed.
    juce::AudioBuffer<float> makeMidPlusSide (float midAmplitude, float sideAmplitude,
                                              double seconds)
    {
        auto buffer = makeComponent (false, 440.0, seconds, midAmplitude);
        const auto side = makeComponent (true, 1000.0, seconds, sideAmplitude);

        for (int channel = 0; channel < 2; ++channel)
            buffer.addFrom (channel, 0, side, channel, 0, buffer.getNumSamples());

        return buffer;
    }

    double componentRmsDb (const juce::AudioBuffer<float>& buffer, bool sideComponent,
                           int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto left  = (double) buffer.getSample (0, start + i);
            const auto right = (double) buffer.getSample (1, start + i);
            const auto value = sideComponent ? 0.5 * (left - right) : 0.5 * (left + right);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    // The tail of the buffer, after the gain ramps have settled.
    double tailRmsDb (const juce::AudioBuffer<float>& buffer, bool sideComponent)
    {
        const auto start = buffer.getNumSamples() / 2;
        return componentRmsDb (buffer, sideComponent, start, buffer.getNumSamples() - start);
    }

    void setFastGateTimes (MyFirstMidSideGateAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::attack, 0.1f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);
        setParameterValue (processor, ParamIDs::hysteresis, 6.0f);
        setParameterValue (processor, ParamIDs::rangeDb, -60.0f);
        setParameterValue (processor, ParamIDs::detectHpf, 20.0f);
        setParameterValue (processor, ParamIDs::monitor, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // A centred signal above both thresholds must come through untouched.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -40.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -35.0f);
        prepare (processor);

        auto input = makeComponent (false, 440.0, 1.0, 0.5f);
        auto processed = input;

        processAll (processor, processed);

        check (std::abs (tailRmsDb (processed, false) - tailRmsDb (input, false)) < 0.01,
               "signal above the threshold passes the mid gate at unity gain");

        double worstError = 0.0;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = processed.getNumSamples() / 2; i < processed.getNumSamples(); ++i)
                worstError = juce::jmax (worstError,
                                         (double) std::abs (processed.getSample (channel, i)
                                                            - input.getSample (channel, i)));

        check (worstError < 1.0e-5, "the mid/side round trip is transparent within 1e-5");
    }

    //==========================================================================
    // Quiet side content is gated out while the centre keeps playing.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -40.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -35.0f);
        prepare (processor);

        auto input = makeMidPlusSide (0.5f, 0.005f, 1.0);
        auto processed = input;

        processAll (processor, processed);

        const auto midLoss = tailRmsDb (input, false) - tailRmsDb (processed, false);
        const auto sideLoss = tailRmsDb (input, true) - tailRmsDb (processed, true);

        check (std::abs (midLoss) < 0.05,
               "the side gate does not touch the centre image");
        check (sideLoss > 40.0,
               "the side gate removes side content below its threshold");
        check (! processor.isSideGateOpen() && processor.isMidGateOpen(),
               "the gate status reports mid open and side closed");
    }

    //==========================================================================
    // The mid gate can remove the centre while the sides stay intact.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -40.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -35.0f);
        prepare (processor);

        auto input = makeComponent (false, 440.0, 1.0, 0.005f);
        const auto side = makeComponent (true, 1000.0, 1.0, 0.4f);

        for (int channel = 0; channel < 2; ++channel)
            input.addFrom (channel, 0, side, channel, 0, input.getNumSamples());

        auto processed = input;

        processAll (processor, processed);

        const auto midLoss = tailRmsDb (input, false) - tailRmsDb (processed, false);
        const auto sideLoss = tailRmsDb (input, true) - tailRmsDb (processed, true);

        check (midLoss > 40.0, "the mid gate removes centre content below its threshold");
        check (std::abs (sideLoss) < 0.05, "the mid gate leaves the sides untouched");
        check (processor.isSideGateOpen() && ! processor.isMidGateOpen(),
               "the gate status reports mid closed and side open");
    }

    //==========================================================================
    // Switching a gate off passes that component regardless of its level.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -40.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -35.0f);
        setParameterValue (processor, ParamIDs::sideGate, 0.0f);
        prepare (processor);

        auto input = makeMidPlusSide (0.5f, 0.005f, 1.0);
        auto processed = input;

        processAll (processor, processed);

        check (std::abs (tailRmsDb (input, true) - tailRmsDb (processed, true)) < 0.05,
               "a disabled side gate passes the raw side signal");
    }

    //==========================================================================
    // Monitor modes route the decoded mid or side to both outputs.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -40.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -35.0f);
        setParameterValue (processor, ParamIDs::monitor, 1.0f);
        prepare (processor);

        auto input = makeMidPlusSide (0.5f, 0.2f, 0.5);
        auto processed = input;

        processAll (processor, processed);

        const auto start = processed.getNumSamples() / 2;
        double worstDifference = 0.0;

        for (int i = start; i < processed.getNumSamples(); ++i)
            worstDifference = juce::jmax (worstDifference,
                                          (double) std::abs (processed.getSample (0, i)
                                                             - processed.getSample (1, i)));

        check (worstDifference < 1.0e-6, "Mid monitor folds both outputs to the mid signal");

        // The side monitor keeps the side signal but flips its polarity.
        setParameterValue (processor, ParamIDs::monitor, 2.0f);
        processed = input;
        processAll (processor, processed);

        worstDifference = 0.0;
        double loudest = 0.0;

        for (int i = start; i < processed.getNumSamples(); ++i)
        {
            const auto left  = (double) processed.getSample (0, i);
            const auto right = (double) processed.getSample (1, i);
            worstDifference = juce::jmax (worstDifference, std::abs (left + right));
            loudest = juce::jmax (loudest, std::abs (left));
        }

        check (worstDifference < 1.0e-6 && loudest > 0.1,
               "Side monitor sends the side signal out with inverted polarity");
    }

    //==========================================================================
    // Both bypass routes hand the input back untouched.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto input = makeMidPlusSide (0.5f, 0.005f, 1.0);
        auto processed = input;

        processAll (processor, processed);

        bool identical = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < processed.getNumSamples(); ++i)
                identical = identical
                            && std::abs (processed.getSample (channel, i)
                                         - input.getSample (channel, i)) < 1.0e-7;

        check (identical, "the bypass parameter passes the input bit-for-bit");
    }

    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        prepare (processor);

        auto input = makeMidPlusSide (0.5f, 0.005f, 1.0);
        auto processed = input;

        // The host bypass crossfades over 20 ms, so compare the second half.
        processAll (processor, processed, true);

        const auto midLoss = tailRmsDb (input, false) - tailRmsDb (processed, false);
        const auto sideLoss = tailRmsDb (input, true) - tailRmsDb (processed, true);

        check (std::abs (midLoss) < 0.01 && std::abs (sideLoss) < 0.01,
               "processBlockBypassed() restores the ungated signal");
    }

    //==========================================================================
    // The attenuation meter reports the deepest gain reduction and clears on read.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setFastGateTimes (processor);
        setParameterValue (processor, ParamIDs::midThreshold, 0.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, 0.0f);
        prepare (processor);

        auto processed = makeMidPlusSide (0.5f, 0.2f, 0.5);
        processAll (processor, processed);

        const auto attenuation = processor.getAttenuationDb();

        check (attenuation > 30.0, "the attenuation meter reports the closed-gate depth");
        check (processor.getAttenuationDb() < 1.0e-3, "reading the meter clears it");
    }

    //==========================================================================
    // Parameter text survives a round trip, including the ms/ s unit.
    {
        MyFirstMidSideGateAudioProcessor processor;
        prepare (processor);

        auto* attack = processor.getValueTreeState().getParameter (ParamIDs::attack);
        auto* release = processor.getValueTreeState().getParameter (ParamIDs::release);
        auto* threshold = processor.getValueTreeState().getParameter (ParamIDs::midThreshold);

        check (attack->getText (attack->getValueForText ("20 ms"), 32) == "20.0 ms",
               "milliseconds parse as milliseconds, not seconds");
        // ATTACK stops at 100 ms, so the seconds case has to use RELEASE.
        check (release->getText (release->getValueForText ("1.50 s"), 32) == "1.50 s",
               "seconds parse as seconds");
        check (threshold->getText (threshold->getValueForText ("-24.50 dB"), 32) == "-24.50 dB",
               "decibel text round-trips through the parameter");
    }

    //==========================================================================
    // Session state restores every control.
    {
        MyFirstMidSideGateAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midThreshold, -12.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -24.0f);
        setParameterValue (processor, ParamIDs::rangeDb, -40.0f);
        setParameterValue (processor, ParamIDs::sideGate, 0.0f);
        setParameterValue (processor, ParamIDs::monitor, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMidSideGateAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& tree = restored.getValueTreeState();
        const auto value = [&tree] (const char* id)
        {
            return tree.getRawParameterValue (id)->load();
        };

        check (std::abs (value (ParamIDs::midThreshold) - -12.0f) < 0.01f
                   && std::abs (value (ParamIDs::sideThreshold) - -24.0f) < 0.01f
                   && std::abs (value (ParamIDs::rangeDb) - -40.0f) < 0.01f,
               "state restores the thresholds and the range");
        check (value (ParamIDs::sideGate) < 0.5f, "state restores the side gate switch");
        check (std::abs (value (ParamIDs::monitor) - 2.0f) < 0.01f, "state restores the monitor mode");
    }

    //==========================================================================
    // Layout support and the editor.
    {
        MyFirstMidSideGateAudioProcessor processor;

        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                            juce::AudioChannelSet::stereo()))
                   && processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                                   juce::AudioChannelSet::mono())),
               "stereo and mono layouts are supported");
        check (! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                              juce::AudioChannelSet::stereo())),
               "asymmetric layouts are rejected");

        // Mono in: the side component is zero, so nothing must blow up.
        setFastGateTimes (processor);
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> mono (1, blockSize);
        fillWithSine (mono, 440.0, sampleRate);
        juce::MidiBuffer midi;
        processor.processBlock (mono, midi);

        bool finite = true;

        for (int i = 0; i < mono.getNumSamples(); ++i)
            finite = finite && std::isfinite (mono.getSample (0, i));

        check (finite, "a mono buffer is processed without NaNs");

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr && editor->getWidth() > 0 && editor->getHeight() > 0,
               "the editor is created with a usable size");
    }

    std::printf ("\n%s\n", failureCount() == 0 ? "all checks passed" : "FAILURES PRESENT");
    return failureCount() == 0 ? 0 : 1;
}
