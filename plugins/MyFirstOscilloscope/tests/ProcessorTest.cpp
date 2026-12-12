// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstOscilloscopeAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstOscilloscopeAudioProcessor& processor,
                  int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstOscilloscopeAudioProcessor& processor,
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
}

int main()
{
    //==========================================================================
    // A scope must not colour the signal: the audio path is a straight copy.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the audio passes through bit-exact");
        check (processor.getLatencySamples() == 0, "the scope reports no latency");
    }

    //==========================================================================
    // The display window is the newest audio, not the oldest buffered audio.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        constexpr int frames = 1000;
        juce::AudioBuffer<float> buffer (2, frames);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < frames; ++i)
                buffer.setSample (channel, i, (float) i / (float) frames);

        processAll (processor, buffer);

        const auto pulled = processor.pullDisplay (256, 1.0f);
        const auto* left = processor.getScope().getChannelData (0);

        check (pulled == 256, "the requested window is returned");
        check (approxEqual (left[0], 744.0f / 1000.0f, 1.0e-6f),
               "the window starts at the oldest requested sample");
        check (approxEqual (left[255], 999.0f / 1000.0f, 1.0e-6f),
               "the window ends at the newest sample");
    }

    //==========================================================================
    // Left and right are captured independently.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();

        for (int i = 0; i < 512; ++i)
        {
            buffer.setSample (0, i, 0.1f);
            buffer.setSample (1, i, 0.5f);
        }

        processAll (processor, buffer);
        processor.pullDisplay (128, 1.0f);

        const auto* left  = processor.getScope().getChannelData (0);
        const auto* right = processor.getScope().getChannelData (1);

        check (approxEqual (left[127], 0.1f), "the left trace holds the left input");
        check (approxEqual (right[127], 0.5f), "the right trace holds the right input");
    }

    //==========================================================================
    // A rising crossing moves the start of the trace to the crossing.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 1000.0, 0.1);
        processAll (processor, buffer);

        constexpr int window = 2048;
        processor.pullDisplay (window, 0.0f);

        const auto* left = processor.getScope().getChannelData (0);

        // The sample just before the new start is rotated to the end of the
        // window, so the pair proves the crossing rather than a lucky value.
        check (left[0] >= 0.0f && left[window - 1] < 0.0f,
               "the trace starts on a rising trigger crossing");
        check (left[1] > left[0], "the trace starts on a rising edge");
    }

    //==========================================================================
    // With no crossing the scope free-runs instead of hiding the signal.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 512);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < 512; ++i)
                buffer.setSample (channel, i, 0.5f);

        processAll (processor, buffer);
        processor.pullDisplay (512, 0.0f);

        const auto* left = processor.getScope().getChannelData (0);

        check (approxEqual (left[0], 0.5f), "an untriggered trace keeps the newest window");
    }

    //==========================================================================
    // A mono input fills both traces so Stereo mode still shows a waveform.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (1, 440.0, 0.1);
        processAll (processor, buffer);

        check (processor.pullDisplay (512, 0.0f) == 512, "a mono input fills the window");

        const auto* left  = processor.getScope().getChannelData (0);
        const auto* right = processor.getScope().getChannelData (1);

        bool identical = true;
        bool finite = true;

        for (int i = 0; i < 512; ++i)
        {
            identical = identical && approxEqual (left[i], right[i], 1.0e-7f);
            finite = finite && std::isfinite (left[i]);
        }

        check (identical, "a mono input appears on both traces");
        check (finite, "the mono trace stays finite");
    }

    //==========================================================================
    // Audio older than the ring is dropped, and the newest audio survives.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        const auto total = waives::scope::ringSize + 4096;
        juce::AudioBuffer<float> buffer (2, total);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < total; ++i)
                buffer.setSample (channel, i, (float) i * 1.0e-5f);

        processAll (processor, buffer);

        const auto pulled = processor.pullDisplay (1024, 1.0f);
        const auto* left = processor.getScope().getChannelData (0);

        check (pulled == 1024, "the ring returns a full window after overflow");
        check (approxEqual (left[0], (float) (total - 1024) * 1.0e-5f, 1.0e-6f),
               "the oldest samples are the ones dropped");
        check (approxEqual (left[1023], (float) (total - 1) * 1.0e-5f, 1.0e-6f),
               "the newest sample is retained after overflow");
    }

    //==========================================================================
    // Host bypass still feeds the scope; the audio stays untouched.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 0.2);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "bypassed audio passes through bit-exact");
        check (processor.pullDisplay (512, 1.0f) == 512, "bypassed audio still reaches the scope");
    }

    //==========================================================================
    // The timebase parameter selects the window length.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (2, 440.0, 0.5);
        processAll (processor, buffer);

        setParameterValue (processor, ParamIDs::timebase, 5.0f);
        const auto frames = processor.updateDisplay();

        check (std::abs (frames - 240) <= 1, "a 5 ms timebase asks for 240 frames at 48 kHz");
    }

    //==========================================================================
    // Layout and state plumbing the host and the CLAP validator rely on.
    {
        MyFirstOscilloscopeAudioProcessor processor;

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
        setParameterValue (processor, ParamIDs::timebase, 25.0f);
        setParameterValue (processor, ParamIDs::trigger, -0.3f);
        setParameterValue (processor, ParamIDs::channel, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstOscilloscopeAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto readReal = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (readReal (ParamIDs::timebase) - 25.0f) < 0.5f,
               "the timebase survives save and load");
        check (std::abs (readReal (ParamIDs::trigger) + 0.3f) < 0.01f,
               "the trigger level survives save and load");
        check (std::abs (readReal (ParamIDs::channel) - 2.0f) < 0.01f,
               "the channel mode survives save and load");
    }

    //==========================================================================
    // Before any audio arrives the display is empty rather than stale.
    {
        MyFirstOscilloscopeAudioProcessor processor;
        prepare (processor);

        check (processor.updateDisplay() == 0, "an empty ring reports no frames");
        check (processor.pullDisplay (0, 0.0f) == 0, "a zero-length pull is harmless");
    }

    return report();
}
