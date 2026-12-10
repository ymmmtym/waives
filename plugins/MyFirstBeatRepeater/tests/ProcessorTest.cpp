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
    constexpr int blockSize = 256;

    class TestPlayHead final : public juce::AudioPlayHead
    {
    public:
        juce::Optional<PositionInfo> getPosition() const override
        {
            if (! hasPosition)
                return {};

            PositionInfo info;
            info.setBpm (bpm);
            info.setPpqPosition (ppq);
            info.setIsPlaying (isPlaying);
            return info;
        }

        void advance (int numSamples)
        {
            ppq += (double) numSamples * bpm / (60.0 * sampleRate);
        }

        double bpm = 120.0;
        double ppq = 0.0;
        bool isPlaying = true;
        bool hasPosition = true;
    };

    void setValue (MyFirstBeatRepeaterAudioProcessor& processor, const char* id, float value)
    {
        if (auto* parameter = processor.getValueTreeState().getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void prepare (MyFirstBeatRepeaterAudioProcessor& processor,
                  TestPlayHead* playHead,
                  int channels = 2)
    {
        processor.setPlayHead (playHead);
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstBeatRepeaterAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     TestPlayHead* playHead,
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

            if (playHead != nullptr)
                playHead->advance (length);
        }
    }

    juce::AudioBuffer<float> makeImpulse (int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        return buffer;
    }

    juce::AudioBuffer<float> makeSine (int numSamples, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);
        fillWithSine (buffer, 220.0, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    float peakNear (const juce::AudioBuffer<float>& buffer, int centre, int radius)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = juce::jmax (0, centre - radius);
                 i <= juce::jmin (buffer.getNumSamples() - 1, centre + radius); ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    float peakOnChannel (const juce::AudioBuffer<float>& buffer, int channel, int start, int end)
    {
        float peak = 0.0f;

        for (int i = juce::jmax (0, start); i < juce::jmin (buffer.getNumSamples(), end); ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    float peakBetween (const juce::AudioBuffer<float>& buffer, int start, int end)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = juce::jmax (0, start); i < juce::jmin (buffer.getNumSamples(), end); ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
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

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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
    // The bypass parameter, set before playback, must be bit-transparent.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::bypass, 1.0f);
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeSine (24000);
        const auto reference = buffer;
        processAll (processor, buffer, &playHead);

        check (buffersMatch (buffer, reference, 0.0f),
               "parameter bypass leaves the signal bit-identical");
    }

    //==========================================================================
    // Host bypass takes the same path.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeImpulse (24000);
        const auto reference = buffer;
        processAll (processor, buffer, &playHead, true);

        check (buffersMatch (buffer, reference, 0.0f),
               "host bypass leaves the signal bit-identical");
    }

    //==========================================================================
    // Mix 0 % is dry; output trim is still applied.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::mix, 0.0f);
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeSine (24000);
        const auto reference = buffer;
        processAll (processor, buffer, &playHead);

        check (buffersMatch (buffer, reference, 0.0f),
               "mix 0 % is a bit-exact passthrough");
    }

    //==========================================================================
    // Chance 0 % never captures, so the grid never engages.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::chance, 0.0f);
        prepare (processor, &playHead);

        auto buffer = makeSine (48000);
        const auto reference = buffer;
        processAll (processor, buffer, &playHead);

        check (buffersMatch (buffer, reference, 0.0f),
               "chance 0 % leaves the signal untouched");
    }

    //==========================================================================
    // Silence stays silent even with the repeater always engaged.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::chance, 100.0f);
        setValue (processor, ParamIDs::repeats, 3.0f);
        prepare (processor, &playHead);

        juce::AudioBuffer<float> buffer (2, 48000);
        buffer.clear();
        processAll (processor, buffer, &playHead);

        check (allFinite (buffer) && peakBetween (buffer, 0, buffer.getNumSamples()) < 1.0e-9f,
               "silence in stays silent out");
    }

    //==========================================================================
    // An impulse is captured on the grid and repeats at the slice period.
    // 1/8 at 120 bpm is 0.25 s = 12000 samples; four repeats end after 48000.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::rate, 1.0f);     // 1/8
        setValue (processor, ParamIDs::repeats, 2.0f);  // 4 repeats
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        // 70000 samples ends after the four repeats but before the next grid
        // boundary would start a fresh capture.
        auto buffer = makeImpulse (70000);
        processAll (processor, buffer, &playHead);

        check (peakNear (buffer, 24000, 8) > 0.9f,
               "the captured impulse repeats one slice later");
        check (peakNear (buffer, 36000, 8) > 0.9f,
               "the repeat continues at the next slice boundary");
        check (peakNear (buffer, 48000, 8) > 0.9f,
               "the last repeat lands on the fourth slice");
        check (peakBetween (buffer, 61000, buffer.getNumSamples()) < 1.0e-6f,
               "the dry signal returns once the repeats are finished");
        check (! processor.isEngaged(),
               "the repeater reports that it has released");
    }

    //==========================================================================
    // The same grid must run without a play head (free-run at the last tempo).
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        playHead.hasPosition = false;
        setValue (processor, ParamIDs::rate, 1.0f);
        setValue (processor, ParamIDs::repeats, 1.0f);  // 2 repeats
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeImpulse (48000);
        processAll (processor, buffer, &playHead);

        check (peakNear (buffer, 24000, 8) > 0.9f,
               "free-run repeats the slice without a transport");
    }

    //==========================================================================
    // Left and right keep their own audio through the capture.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::rate, 1.0f);
        setValue (processor, ParamIDs::repeats, 2.0f);
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeImpulse (96000);
        buffer.clear (1, 0, buffer.getNumSamples());   // impulse on the left only
        processAll (processor, buffer, &playHead);

        check (peakNear (buffer, 24000, 8) > 0.9f,
               "the left channel repeats its own slice");
        check (peakOnChannel (buffer, 1, 0, buffer.getNumSamples()) < 1.0e-6f,
               "the right channel stays silent when it captured silence");
    }

    //==========================================================================
    // The output trim scales the dry signal by the expected number of dB.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::chance, 0.0f);
        setValue (processor, ParamIDs::output, -12.0f);
        prepare (processor, &playHead);

        auto buffer = makeSine (24000);
        const auto reference = buffer;
        processAll (processor, buffer, &playHead);

        const auto deltaDb = juce::Decibels::gainToDecibels (rms (buffer, 0) / rms (reference, 0), -120.0);

        check (std::abs (deltaDb + 12.0) < 0.1,
               "output -12 dB trims the dry path by 12 dB");
    }

    //==========================================================================
    // A long, loud run stays finite and bounded.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::rate, 3.0f);     // 1/32
        setValue (processor, ParamIDs::repeats, 3.0f);  // 8 repeats
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead);

        auto buffer = makeSine (48000 * 2, 0.9f);
        processAll (processor, buffer, &playHead);

        check (allFinite (buffer) && peakBetween (buffer, 0, buffer.getNumSamples()) <= 1.0f,
               "a dense 1/32 repeat of a loud tone stays bounded");
    }

    //==========================================================================
    // A mono buffer is supported and does not produce garbage.
    {
        MyFirstBeatRepeaterAudioProcessor processor;
        TestPlayHead playHead;
        setValue (processor, ParamIDs::rate, 1.0f);
        setValue (processor, ParamIDs::repeats, 1.0f);
        setValue (processor, ParamIDs::chance, 100.0f);
        prepare (processor, &playHead, 1);

        juce::AudioBuffer<float> buffer (1, 48000);
        fillWithSine (buffer, 220.0, sampleRate);
        processAll (processor, buffer, &playHead);

        check (allFinite (buffer) && peakBetween (buffer, 0, buffer.getNumSamples()) > 0.1f,
               "mono in / mono out keeps a usable signal");
    }

    //==========================================================================
    // Bus layout support.
    {
        MyFirstBeatRepeaterAudioProcessor processor;

        const auto monoLayout = waives::test::makeLayout (juce::AudioChannelSet::mono(),
                                                          juce::AudioChannelSet::mono());
        const auto stereoLayout = waives::test::makeLayout (juce::AudioChannelSet::stereo(),
                                                            juce::AudioChannelSet::stereo());

        check (processor.isBusesLayoutSupported (monoLayout),
               "mono in / mono out is supported");
        check (processor.isBusesLayoutSupported (stereoLayout),
               "stereo in / stereo out is supported");
    }

    //==========================================================================
    // Session state round-trips through the value tree.
    {
        MyFirstBeatRepeaterAudioProcessor processor;

        setValue (processor, ParamIDs::rate, 3.0f);
        setValue (processor, ParamIDs::repeats, 2.0f);
        setValue (processor, ParamIDs::chance, 12.5f);
        setValue (processor, ParamIDs::mix, 80.0f);
        setValue (processor, ParamIDs::output, -3.0f);
        setValue (processor, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstBeatRepeaterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredApvts = restored.getValueTreeState();

        const auto matches = [&restoredApvts] (const char* id, float expected)
        {
            return std::abs (restoredApvts.getRawParameterValue (id)->load() - expected) < 1.0e-4f;
        };

        check (matches (ParamIDs::rate, 3.0f)
                   && matches (ParamIDs::repeats, 2.0f)
                   && matches (ParamIDs::chance, 12.5f)
                   && matches (ParamIDs::mix, 80.0f)
                   && matches (ParamIDs::output, -3.0f)
                   && matches (ParamIDs::bypass, 1.0f),
               "state round-trips every parameter");
    }

    return waives::test::report();
}
