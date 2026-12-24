// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.
//
// The click trains are exact: one hit every 60 / bpm seconds, so the detector
// has a single right answer to find and a wrong lag shows up immediately.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTempoDetectorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTempoDetectorAudioProcessor& processor,
                  int channels = 2,
                  int samplesPerBlock = blockSize)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, samplesPerBlock);
        processor.prepareToPlay (sampleRate, samplesPerBlock);
    }

    void processAll (MyFirstTempoDetectorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int samplesPerBlock = blockSize,
                     bool hostBypass = false)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += samplesPerBlock)
        {
            const auto length = juce::jmin (samplesPerBlock,
                                            buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    // 4 ms decaying body per hit, so a whole click falls inside one 10 ms hop.
    void fillWithClicks (juce::AudioBuffer<float>& buffer, double bpm)
    {
        const auto period = sampleRate * 60.0 / bpm;
        const auto clickLength = sampleRate * 0.004;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto position = std::fmod ((double) i, period);

                samples[i] = position < clickLength
                               ? 0.8f * (float) std::exp (-position / (sampleRate * 0.001))
                               : 0.0f;
            }
        }
    }

    struct Detection
    {
        float bpm;
        float confidence;
    };

    Detection detect (double bpm,
                      int samplesPerBlock = blockSize,
                      bool hostBypass = false,
                      float minBpm = 60.0f,
                      float maxBpm = 200.0f)
    {
        MyFirstTempoDetectorAudioProcessor processor;
        prepare (processor, 2, samplesPerBlock);
        setParameterValue (processor, ParamIDs::minBpm, minBpm);
        setParameterValue (processor, ParamIDs::maxBpm, maxBpm);

        juce::AudioBuffer<float> buffer (2, (int) std::lround (sampleRate * 8.0));
        fillWithClicks (buffer, bpm);
        processAll (processor, buffer, samplesPerBlock, hostBypass);

        return { processor.getDetectedBpm(), processor.getConfidence() };
    }
}

//==============================================================================
int main()
{
    // Layout and latency.
    {
        MyFirstTempoDetectorAudioProcessor processor;
        const auto stereo = juce::AudioChannelSet::stereo();

        check (processor.isBusesLayoutSupported (makeLayout (stereo, stereo)),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                             juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (makeLayout (stereo, juce::AudioChannelSet::mono())),
               "a stereo input cannot be paired with a mono output");
        check (juce::approximatelyEqual (processor.getTailLengthSeconds(), 0.0),
               "the analyser adds no tail");
    }

    // The plugin is an analyser: the samples come out exactly as they went in.
    {
        MyFirstTempoDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer);

        juce::AudioBuffer<float> reference (2, 4096);
        reference.makeCopyOf (buffer);

        processAll (processor, buffer);

        bool identical = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                identical = identical && buffer.getSample (channel, i) == reference.getSample (channel, i);

        check (identical, "processBlock passes the audio through bit-exactly");
    }

    // Tempo detection.
    {
        const auto at120 = detect (120.0);
        check (std::abs (at120.bpm - 120.0f) <= 2.0f,
               "a 120 BPM click train reads 120 BPM");
        check (at120.confidence > 0.5f,
               "a steady click train reports high confidence");
    }

    {
        const auto at90 = detect (90.0);
        check (std::abs (at90.bpm - 90.0f) <= 2.0f, "a 90 BPM click train reads 90 BPM");
    }

    {
        const auto at174 = detect (174.0);
        check (std::abs (at174.bpm - 174.0f) <= 3.0f, "a 174 BPM click train reads 174 BPM");
    }

    {
        const auto at75 = detect (75.0);
        check (std::abs (at75.bpm - 75.0f) <= 2.0f, "a slow 75 BPM click train reads 75 BPM");
    }

    // Block size must not matter: the hop accumulator carries over.
    {
        const auto withBigBlocks = detect (120.0, 4096);
        check (std::abs (withBigBlocks.bpm - 120.0f) <= 2.0f,
               "detection is independent of the host block size");
    }

    // A host bypass only stops the audio path, not the meter.
    {
        const auto bypassed = detect (120.0, blockSize, true);
        check (std::abs (bypassed.bpm - 120.0f) <= 2.0f,
               "processBlockBypassed keeps the detector running");
    }

    // Silence must not invent a tempo.
    {
        MyFirstTempoDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate * 4);
        buffer.clear();
        processAll (processor, buffer);

        check (processor.getConfidence() < 0.05f, "silence reports no confidence");
        check (processor.getDetectedBpm() <= 0.0f, "silence leaves the BPM readout empty");
    }

    // The search range is honoured: 120 BPM inside 100..140 still reads 120.
    {
        const auto narrowed = detect (120.0, blockSize, false, 100.0f, 140.0f);
        check (std::abs (narrowed.bpm - 120.0f) <= 3.0f,
               "a narrowed BPM range still finds the tempo");
    }

    // A tempo outside the range cannot be reported; the readout stays inside it.
    {
        const auto outOfRange = detect (60.0, blockSize, false, 150.0f, 200.0f);
        const auto inside = outOfRange.bpm >= 149.0f && outOfRange.bpm <= 201.0f;
        check (inside || outOfRange.confidence < 0.05f,
               "a tempo below the range is either rejected or clamped into it");
    }

    // Reset clears the estimate.
    {
        MyFirstTempoDetectorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate * 6);
        fillWithClicks (buffer, 120.0);
        processAll (processor, buffer);

        check (processor.getDetectedBpm() > 0.0f, "the detector locks onto the click train");

        processor.requestReset();

        juce::AudioBuffer<float> silent (2, 512);
        silent.clear();
        processAll (processor, silent);

        check (processor.getDetectedBpm() <= 0.0f, "reset clears the BPM readout");
    }

    // Parameter text round trip (the CLAP validator checks this).
    {
        MyFirstTempoDetectorAudioProcessor processor;
        auto* minBpm = processor.getValueTreeState().getParameter (ParamIDs::minBpm);
        auto* sensitivity = processor.getValueTreeState().getParameter (ParamIDs::sensitivity);

        check (minBpm->getText (minBpm->convertTo0to1 (90.0f), 8) == juce::String ("90 BPM"),
               "Min BPM prints as \"90 BPM\"");

        const auto percentText = sensitivity->getText (sensitivity->convertTo0to1 (0.5f), 8);
        check (percentText == juce::String ("50 %"),
               "Sensitivity prints as a percentage");
        check (std::abs (sensitivity->getValueForText ("50 %") - 0.5f) < 1.0e-4f,
               "Sensitivity parses its own text back to 0.5");
    }

    std::printf ("%s\n", failureCount() == 0 ? "all checks passed" : "checks failed");
    return failureCount() == 0 ? 0 : 1;
}
