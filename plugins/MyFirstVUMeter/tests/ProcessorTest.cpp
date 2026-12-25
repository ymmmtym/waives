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

    void setParameterValue (MyFirstVUMeterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVUMeterAudioProcessor& processor,
                  int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstVUMeterAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeTone (int channels, double seconds, float amplitude,
                                       double frequency = 1000.0)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    /** Amplitude of a sine whose RMS equals the given calibration level. */
    float sineAmplitudeForRmsDb (float decibels)
    {
        return (float) (std::sqrt (2.0) * std::pow (10.0, (double) decibels / 20.0));
    }
}

int main()
{
    //==========================================================================
    // A meter must not colour the signal: the audio path is a straight copy.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeTone (2, 1.0, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the audio passes through bit-exact");
        check (processor.getLatencySamples() == 0, "the meter reports no latency");
    }

    //==========================================================================
    // 0 VU is whatever the calibration says: a sine at the calibration RMS
    // level settles on 0 VU.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::calibration, -18.0f);

        auto buffer = makeTone (2, 4.0, sineAmplitudeForRmsDb (-18.0f));
        processAll (processor, buffer);

        check (std::abs (processor.getVuLevel (0)) < 0.5f,
               "a -18 dBFS RMS sine reads 0 VU at the -18 dBFS calibration");
        check (std::abs (processor.getVuLevel (1)) < 0.5f,
               "both channels read the same on identical signals");
    }

    //==========================================================================
    // The calibration parameter moves the reference, not the measured level.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::calibration, -12.0f);

        auto buffer = makeTone (2, 4.0, sineAmplitudeForRmsDb (-18.0f));
        processAll (processor, buffer);

        check (std::abs (processor.getVuLevel (0) - (-6.0f)) < 0.5f,
               "the same signal reads -6 VU against a -12 dBFS calibration");
    }

    //==========================================================================
    // The ballistics integrate: a short burst reads low and then falls slowly.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);

        auto burst = makeTone (2, 0.02, sineAmplitudeForRmsDb (-18.0f));
        processAll (processor, burst);

        check (processor.getVuLevel (0) < -6.0f,
               "a 20 ms burst does not slam the needle to 0 VU");

        auto settle = makeTone (2, 4.0, sineAmplitudeForRmsDb (-18.0f));
        processAll (processor, settle);

        const auto beforeSilence = processor.getVuLevel (0);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.5));
        silence.clear();
        processAll (processor, silence);

        const auto afterHalfSecond = processor.getVuLevel (0);

        check (beforeSilence > -0.5f, "a sustained tone settles at 0 VU");
        check (afterHalfSecond > beforeSilence - 12.0f,
               "the needle falls slowly over 0.5 s of silence");

        juce::AudioBuffer<float> longSilence (2, (int) (sampleRate * 5.0));
        longSilence.clear();
        processAll (processor, longSilence);

        check (processor.getVuLevel (0) < -40.0f,
               "the needle reaches silence after a long decay");
    }

    //==========================================================================
    // Channels are independent.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeTone (2, 4.0, sineAmplitudeForRmsDb (-18.0f));
        buffer.clear (1, 0, buffer.getNumSamples());

        processAll (processor, buffer);

        check (std::abs (processor.getVuLevel (0)) < 0.5f,
               "the channel with signal reads 0 VU");
        check (processor.getVuLevel (1) < -40.0f,
               "the silent channel stays at the bottom of the scale");
    }

    //==========================================================================
    // Sample peak is read in dBFS and cleared by reading it.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeTone (2, 0.5, 0.5f);
        processAll (processor, buffer);

        const auto peak = processor.readPeakDb (0);

        check (std::abs (peak - (-6.02f)) < 0.1f,
               "a 0.5 amplitude sine peaks at -6 dBFS");
        check (processor.readPeakDb (0) < -100.0f,
               "reading the peak hold clears it");
    }

    //==========================================================================
    // The host bypass path is still a meter, not a mute.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor);

        auto buffer = makeTone (2, 1.0, sineAmplitudeForRmsDb (-18.0f));
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference), "the bypass path leaves the audio untouched");
        check (processor.getVuLevel (0) > -1.0f, "the bypass path keeps metering");
    }

    //==========================================================================
    // A mono track drives both meters.
    {
        MyFirstVUMeterAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeTone (1, 4.0, sineAmplitudeForRmsDb (-18.0f));
        processAll (processor, buffer);

        check (std::abs (processor.getVuLevel (0)) < 0.5f, "mono reads 0 VU");
        check (std::abs (processor.getVuLevel (1) - processor.getVuLevel (0)) < 1.0e-6f,
               "the second meter mirrors a mono signal");
    }

    //==========================================================================
    // Layout and state plumbing the host and the CLAP validator rely on.
    {
        MyFirstVUMeterAudioProcessor processor;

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
        setParameterValue (processor, ParamIDs::calibration, -14.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstVUMeterAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getCalibrationDb() - (-14.0f)) < 1.0e-4f,
               "the calibration setting survives save and load");
    }

    return report();
}
