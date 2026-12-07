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

    void setParameterValue (MyFirstCorrelationMeterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCorrelationMeterAudioProcessor& processor,
                  int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstCorrelationMeterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (int channels, double frequency, double seconds)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (0.5f);
        return buffer;
    }

    bool isFinite (float value) { return std::isfinite (value); }
}

int main()
{
    //==========================================================================
    // A meter must not colour the signal: the audio path is a straight copy.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the audio passes through bit-exact");
        check (processor.getLatencySamples() == 0, "the meter reports no latency");
    }

    //==========================================================================
    // Identical channels are mono: correlation +1 and no side energy.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 2.0);
        processAll (processor, buffer);

        check (std::abs (processor.getCorrelation() - 1.0f) < 0.01f,
               "identical channels read as fully correlated");
        check (processor.getStereoWidthPercent() < 1.0f,
               "identical channels report no stereo width");
    }

    //==========================================================================
    // An inverted right channel cancels in mono: correlation -1, full width.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 2.0);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);

        processAll (processor, buffer);

        check (std::abs (processor.getCorrelation() + 1.0f) < 0.01f,
               "an inverted channel reads as fully out of phase");
        check (processor.getStereoWidthPercent() > 99.0f,
               "an inverted channel reports full stereo width");
    }

    //==========================================================================
    // A signal on one side only is uncorrelated and half wide.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 2.0);
        buffer.clear (1, 0, buffer.getNumSamples());

        processAll (processor, buffer);

        check (std::abs (processor.getCorrelation()) < 0.01f,
               "a one-sided signal reads as uncorrelated");
        check (std::abs (processor.getStereoWidthPercent() - 50.0f) < 1.0f,
               "a one-sided signal reports half stereo width");
    }

    //==========================================================================
    // Silence must not divide by zero: the readings stay finite and zero.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4800);
        buffer.clear();

        processAll (processor, buffer);

        check (isFinite (processor.getCorrelation()) && std::abs (processor.getCorrelation()) < 1.0e-6f,
               "silence reports a finite correlation of zero");
        check (isFinite (processor.getStereoWidthPercent()) && processor.getStereoWidthPercent() < 1.0e-6f,
               "silence reports a finite width of zero");
    }

    //==========================================================================
    // A mono track is by definition mono compatible.
    {
        MyFirstCorrelationMeterAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (1, 440.0, 1.0);
        processAll (processor, buffer);

        check (std::abs (processor.getCorrelation() - 1.0f) < 0.01f,
               "a mono buffer reads as fully correlated");
        check (processor.getStereoWidthPercent() < 1.0f, "a mono buffer reports no width");
    }

    //==========================================================================
    // The window control changes how quickly the estimate follows the signal.
    {
        MyFirstCorrelationMeterAudioProcessor fast;
        MyFirstCorrelationMeterAudioProcessor slow;

        for (auto* processor : { &fast, &slow })
            prepare (*processor);

        setParameterValue (fast, ParamIDs::window, 50.0f);
        setParameterValue (slow, ParamIDs::window, 2000.0f);

        // Two seconds of mono, then a short burst of out-of-phase material.
        auto buffer = makeSine (2, 440.0, 2.2);
        buffer.applyGain (1, (int) (sampleRate * 2.0), (int) (sampleRate * 0.2), -1.0f);

        auto fastBuffer = buffer;
        auto slowBuffer = buffer;

        processAll (fast, fastBuffer);
        processAll (slow, slowBuffer);

        check (fast.getCorrelation() < slow.getCorrelation(),
               "a short window follows an out-of-phase burst faster than a long one");
    }

    //==========================================================================
    // Layout and state plumbing the host and the CLAP validator rely on.
    {
        MyFirstCorrelationMeterAudioProcessor processor;

        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                             juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                             juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                               juce::AudioChannelSet::stereo())),
               "mismatched layouts are rejected");

        prepare (processor);
        setParameterValue (processor, ParamIDs::window, 750.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCorrelationMeterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* parameter = restored.getValueTreeState().getParameter (ParamIDs::window);
        const auto window = parameter->convertFrom0to1 (parameter->getValue());

        check (std::abs (window - 750.0f) < 0.5f, "the window setting survives save and load");
    }

    return report();
}
