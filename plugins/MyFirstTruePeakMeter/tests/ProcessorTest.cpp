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

    // 1.41421356 amplitude at 45 degrees: every sample lands on +/-0.707, so
    // the sample peak reads -3 dBFS while the waveform itself reaches 0 dBFS.
    constexpr float interSampleAmplitude = 1.41421356f;

    void setParameterValue (MyFirstTruePeakMeterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTruePeakMeterAudioProcessor& processor,
                  double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstTruePeakMeterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double rate, float amplitude,
                                       double phase, double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                           * frequency * i / rate + phase);
        }

        return buffer;
    }

    /** Runs `seconds` of audio, throws the startup transient away, then
        measures the steady state. */
    MyFirstTruePeakMeterAudioProcessor::MeterValues measure (MyFirstTruePeakMeterAudioProcessor& processor,
                                                             double frequency, float amplitude,
                                                             double phase, double rate = sampleRate)
    {
        auto warmUp = makeSine (frequency, rate, amplitude, phase, 1.0);
        processAll (processor, warmUp);
        processor.readAndClearPeaks();

        auto steady = makeSine (frequency, rate, amplitude, phase, 0.5);
        processAll (processor, steady);

        return processor.readAndClearPeaks();
    }
}

int main()
{
    // --- The meter does not touch the audio -------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        fillWithSine (buffer);
        const auto original = buffer;

        processAll (processor, buffer);

        check (buffersMatch (original, buffer, 1.0e-9f),
               "processBlock leaves the audio bit-exact");
    }

    // --- Silence ---------------------------------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();

        processAll (processor, buffer);
        const auto values = processor.readAndClearPeaks();

        check (values.samplePeakDb <= -99.0f && values.truePeakDb <= -99.0f,
               "digital silence reads as the -100 dB floor");
    }

    // --- Inter-sample peak: the whole point of the plugin -----------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        // 12 kHz is exactly fs/4; at 45 degrees the samples sit at +/-0.707.
        const auto values = measure (processor, 12000.0, 1.0f, juce::MathConstants<double>::pi / 4.0);

        check (std::abs (values.samplePeakDb - (-3.01f)) < 0.1f,
               "45-degree fs/4 sine has a -3.01 dBFS sample peak");
        check (std::abs (values.truePeakDb) < 0.35f,
               "the same sine reads 0 dBTP: the peak falls between samples");
        check (values.truePeakDb - values.samplePeakDb > 2.5f,
               "true peak exceeds sample peak by about 3 dB");
    }

    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        const auto values = measure (processor, 12000.0, interSampleAmplitude,
                                     juce::MathConstants<double>::pi / 4.0);

        check (std::abs (values.truePeakDb - 3.01f) < 0.35f,
               "an inter-sample peak above 0 dBFS is reported as +3 dBTP");
        // At fs/4 and 45 degrees the samples land on +/-1.0, so the sample
        // peak sits at 0 dBFS while the waveform peaks 3 dB above it.
        check (std::abs (values.samplePeakDb) < 0.1f,
               "the sample peak of that signal sits at 0 dBFS");
    }

    // --- Low frequencies must not read high -------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        const auto values = measure (processor, 60.0, 1.0f, juce::MathConstants<double>::pi / 2.0);

        check (std::abs (values.truePeakDb) < 0.1f,
               "a 60 Hz sine at 0 dBFS reads 0 dBTP, not an inflated peak");
        check (std::abs (values.samplePeakDb) < 0.05f,
               "its sample peak is 0 dBFS");
    }

    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        const auto values = measure (processor, 997.0, 1.0f, 0.0);

        check (std::abs (values.truePeakDb) < 0.1f,
               "a 997 Hz sine at 0 dBFS reads 0 dBTP");
    }

    // --- Sample rate independence ----------------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor, 96000.0);

        const auto values = measure (processor, 24000.0, interSampleAmplitude,
                                     juce::MathConstants<double>::pi / 4.0, 96000.0);

        check (std::abs (values.truePeakDb - 3.01f) < 0.35f,
               "fs/4 at 96 kHz reports the same +3 dBTP");
    }

    // --- Reading clears the meter ----------------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, sampleRate, 0.5f, 0.0, 0.25);
        processAll (processor, buffer);

        const auto first = processor.readAndClearPeaks();
        const auto second = processor.readAndClearPeaks();

        check (first.truePeakDb > -12.0f, "a -6 dBFS sine is metered");
        check (second.truePeakDb <= -99.0f, "reading the peaks clears them");
    }

    // --- Host bypass stops metering without changing the audio -----------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, sampleRate, 1.0f, 0.0, 0.25);
        const auto original = buffer;

        processAll (processor, buffer, true);
        const auto values = processor.readAndClearPeaks();

        check (buffersMatch (original, buffer, 1.0e-9f),
               "processBlockBypassed leaves the audio untouched");
        check (values.truePeakDb <= -99.0f,
               "processBlockBypassed does not move the meters");
    }

    // --- Mono input ------------------------------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 1000.0, sampleRate);

        processAll (processor, buffer);
        const auto values = processor.readAndClearPeaks();

        check (values.samplePeakDb > -1.0f && values.truePeakDb >= values.samplePeakDb - 0.1f,
               "a mono layout is metered too");
    }

    // --- State ------------------------------------------------------------
    {
        MyFirstTruePeakMeterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::reference, -9.0f);
        setParameterValue (processor, ParamIDs::hold, 0.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTruePeakMeterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getReferenceDb() - (-9.0f)) < 0.01f,
               "the reference level survives a state round trip");
        check (! restored.isHoldingPeaks(), "the hold switch survives a state round trip");
        check (processor.isHoldingPeaks() == false, "hold can be switched off");
    }

    return report();
}
