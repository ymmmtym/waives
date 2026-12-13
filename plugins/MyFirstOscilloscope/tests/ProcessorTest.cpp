// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <algorithm>
#include <cmath>
#include <memory>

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

    std::unique_ptr<MyFirstOscilloscopeAudioProcessor> makeProcessor (double rate = sampleRate,
                                                                     int channels = 2)
    {
        auto processor = std::make_unique<MyFirstOscilloscopeAudioProcessor>();
        processor->setPlayConfigDetails (channels, channels, rate, blockSize);
        processor->prepareToPlay (rate, blockSize);
        return processor;
    }

    void processAll (MyFirstOscilloscopeAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeConstant (float left, float right, int length = 4096)
    {
        juce::AudioBuffer<float> buffer (2, length);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);
            const auto value = channel == 0 ? left : right;

            for (int i = 0; i < length; ++i)
                samples[i] = value;
        }

        return buffer;
    }

    float peakMagnitude (const std::array<float, waives::scope::maxWindow>& window, int count)
    {
        auto peak = 0.0f;

        for (int i = 0; i < count; ++i)
            peak = juce::jmax (peak, std::abs (window[(size_t) i]));

        return peak;
    }

    bool allApprox (const std::array<float, waives::scope::maxWindow>& window, int count,
                    float expected, float tolerance = 1.0e-5f)
    {
        for (int i = 0; i < count; ++i)
            if (std::abs (window[(size_t) i] - expected) > tolerance)
                return false;

        return true;
    }
}

int main()
{
    //--------------------------------------------------------------------------
    // The audio path is untouched: the scope only listens.
    {
        auto processor = makeProcessor();

        auto input = makeSine (440.0, 0.5, 0.3);
        auto processed = input;
        processAll (*processor, processed);

        check (buffersMatch (input, processed), "processBlock leaves the audio bit-exact");
    }

    //--------------------------------------------------------------------------
    // Host bypass is also a plain passthrough.
    {
        auto processor = makeProcessor();

        auto input = makeSine (440.0, 0.25, 0.3);
        auto processed = input;

        juce::MidiBuffer midi;
        processor->processBlockBypassed (processed, midi);

        check (buffersMatch (input, processed), "processBlockBypassed leaves the audio bit-exact");
    }

    //--------------------------------------------------------------------------
    // A rising zero crossing starts the window, and 100 Hz at 48 kHz is exactly
    // one screen (480 samples) for the default 10 ms.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::autoTrigger, 0.0f);
        setParameterValue (*processor, ParamIDs::triggerLevel, 0.0f);
        setParameterValue (*processor, ParamIDs::triggerEdge, 0.0f);

        auto input = makeSine (100.0, 0.2, 0.8);
        processAll (*processor, input);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        check (processor->pullWaveform (window.data(), count), "a rising trigger produces a window");
        check (count == 480, "the default 10 ms window is 480 samples at 48 kHz");
        check (std::abs (window[0]) < 0.05f, "the window starts on the zero crossing");
        check (window[120] > 0.6f, "the rising edge reaches the positive peak");
    }

    //--------------------------------------------------------------------------
    // The falling edge trigger starts on the other side of the waveform.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::autoTrigger, 0.0f);
        setParameterValue (*processor, ParamIDs::triggerEdge, 1.0f);

        auto input = makeSine (100.0, 0.2, 0.8);
        processAll (*processor, input);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        check (processor->pullWaveform (window.data(), count), "a falling trigger produces a window");
        check (std::abs (window[0]) < 0.05f, "the falling window starts on the zero crossing");
        check (window[120] < -0.6f, "the falling edge reaches the negative peak");
    }

    //--------------------------------------------------------------------------
    // Without a crossing, auto trigger decides between the newest window and
    // no frame at all.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::triggerLevel, 0.0f);

        auto dc = makeConstant (0.5f, 0.5f);
        processAll (*processor, dc);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        setParameterValue (*processor, ParamIDs::autoTrigger, 0.0f);
        check (! processor->pullWaveform (window.data(), count),
               "without auto trigger a missing crossing reports no frame");

        setParameterValue (*processor, ParamIDs::autoTrigger, 1.0f);
        check (processor->pullWaveform (window.data(), count),
               "auto trigger falls back to the newest window");
        check (allApprox (window, count, 0.5f), "the fallback window holds the DC input");
    }

    //--------------------------------------------------------------------------
    // Left / right / mid / side selection.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::autoTrigger, 1.0f);

        auto input = makeConstant (0.5f, -0.5f);
        processAll (*processor, input);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        setParameterValue (*processor, ParamIDs::channel, 0.0f);
        processAll (*processor, input);
        check (processor->pullWaveform (window.data(), count)
                   && allApprox (window, count, 0.5f),
               "left channel shows +0.5");

        setParameterValue (*processor, ParamIDs::channel, 1.0f);
        processAll (*processor, input);
        check (processor->pullWaveform (window.data(), count)
                   && allApprox (window, count, -0.5f),
               "right channel shows -0.5");

        setParameterValue (*processor, ParamIDs::channel, 2.0f);
        processAll (*processor, input);
        check (processor->pullWaveform (window.data(), count)
                   && allApprox (window, count, 0.0f),
               "mid sums the out-of-phase pair to zero");

        setParameterValue (*processor, ParamIDs::channel, 3.0f);
        processAll (*processor, input);
        check (processor->pullWaveform (window.data(), count)
                   && allApprox (window, count, 0.5f),
               "side keeps the difference of the out-of-phase pair");
    }

    //--------------------------------------------------------------------------
    // Freeze stops new audio from entering the history.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::autoTrigger, 1.0f);

        auto input = makeSine (100.0, 0.1, 0.8);
        processAll (*processor, input);

        setParameterValue (*processor, ParamIDs::freeze, 1.0f);

        juce::AudioBuffer<float> silence (2, 8192);
        silence.clear();
        processAll (*processor, silence);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        check (processor->pullWaveform (window.data(), count), "freeze keeps the last window");
        check (peakMagnitude (window, count) > 0.5f, "frozen audio is still the captured sine");
    }

    //--------------------------------------------------------------------------
    // The time knob sets the window length and the display gain scales only
    // the display.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::timeMs, 20.0f);

        check (processor->getWindowSamples() == 960, "20 ms is 960 samples at 48 kHz");

        auto input = makeSine (100.0, 0.2, 0.8);
        processAll (*processor, input);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        setParameterValue (*processor, ParamIDs::displayGain, -6.0f);
        check (processor->pullWaveform (window.data(), count), "a 20 ms window is produced");
        check (count == 960, "the pulled window follows the time knob");
        check (peakMagnitude (window, count) < 0.45f, "-6 dB display gain scales the drawing");
    }

    //--------------------------------------------------------------------------
    // A mono session captures the only channel.
    {
        auto processor = makeProcessor (sampleRate, 1);

        juce::AudioBuffer<float> mono (1, 4096);
        fillWithSine (mono, 100.0, sampleRate);
        mono.applyGain (0.6f);
        processAll (*processor, mono);

        std::array<float, waives::scope::maxWindow> window {};
        int count = 0;

        check (processor->pullWaveform (window.data(), count), "mono input produces a window");
        check (peakMagnitude (window, count) > 0.5f, "mono input reaches the display");
    }

    //--------------------------------------------------------------------------
    // Parameter state survives a save/load round trip.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::timeMs, 33.0f);
        setParameterValue (*processor, ParamIDs::triggerLevel, -0.4f);
        setParameterValue (*processor, ParamIDs::triggerEdge, 1.0f);
        setParameterValue (*processor, ParamIDs::displayGain, 6.0f);
        setParameterValue (*processor, ParamIDs::channel, 2.0f);

        juce::MemoryBlock state;
        processor->getStateInformation (state);

        auto restored = makeProcessor();
        restored->setStateInformation (state.getData(), (int) state.getSize());

        const auto readBack = [&restored] (const char* id)
        {
            auto* parameter = restored->getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (readBack (ParamIDs::timeMs) - 33.0f) < 0.01f,
               "time survives the state round trip");
        check (std::abs (readBack (ParamIDs::triggerLevel) + 0.4f) < 0.01f,
               "trigger level survives the state round trip");
        check (readBack (ParamIDs::triggerEdge) > 0.5f,
               "trigger edge survives the state round trip");
        check (std::abs (readBack (ParamIDs::displayGain) - 6.0f) < 0.01f,
               "display gain survives the state round trip");
        check (std::abs (readBack (ParamIDs::channel) - 2.0f) < 0.01f,
               "channel survives the state round trip");
    }

    return report();
}
