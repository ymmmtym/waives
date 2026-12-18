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

    using Bins = std::array<float, waives::spectrogram::numBins>;

    void setParameterValue (MyFirstSpectrogramAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    std::unique_ptr<MyFirstSpectrogramAudioProcessor> makeProcessor (double rate = sampleRate,
                                                                    int channels = 2)
    {
        auto processor = std::make_unique<MyFirstSpectrogramAudioProcessor>();
        processor->setPlayConfigDetails (channels, channels, rate, blockSize);
        processor->prepareToPlay (rate, blockSize);
        return processor;
    }

    void processAll (MyFirstSpectrogramAudioProcessor& processor,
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

    /** Pulls until a column arrives and returns its peak bin. */
    int pullPeakBin (MyFirstSpectrogramAudioProcessor& processor, Bins& bins)
    {
        for (int attempt = 0; attempt < 16; ++attempt)
            if (processor.pullFrame (bins))
                break;

        auto peakIndex = 0;

        for (int i = 1; i < (int) bins.size(); ++i)
            if (bins[(size_t) i] > bins[(size_t) peakIndex])
                peakIndex = i;

        return peakIndex;
    }

    double binToHz (int bin, double rate = sampleRate)
    {
        return (double) bin * rate / (double) waives::spectrogram::fftSize;
    }
}

int main()
{
    //--------------------------------------------------------------------------
    // The audio path is untouched: the waterfall only listens.
    {
        auto processor = makeProcessor();

        auto input = makeSine (440.0, 0.5, 0.3);
        auto processed = input;
        processAll (*processor, processed);

        check (buffersMatch (input, processed), "processBlock leaves the audio bit-exact");
    }

    //--------------------------------------------------------------------------
    // A tone shows up in the right bin of the column.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::tilt, 0.0f);

        auto input = makeSine (1000.0, 1.0, 0.5);
        processAll (*processor, input);

        Bins bins {};
        const auto peak = pullPeakBin (*processor, bins);

        check (std::abs (binToHz (peak) - 1000.0) < 60.0,
               "1 kHz input peaks in the bin around 1 kHz");
    }

    //--------------------------------------------------------------------------
    // One column per hop: the time axis advances every fftSize / 2 samples.
    {
        auto processor = makeProcessor();
        Bins bins {};

        juce::AudioBuffer<float> quarter (2, waives::spectrogram::hopSize / 2);
        fillWithSine (quarter, 500.0, sampleRate);
        processAll (*processor, quarter);

        check (! processor->pullFrame (bins),
               "no column before half a window has arrived");

        juce::AudioBuffer<float> half (2, waives::spectrogram::hopSize);
        fillWithSine (half, 500.0, sampleRate);
        processAll (*processor, half);

        check (processor->pullFrame (bins), "the first column arrives after one hop");

        juce::AudioBuffer<float> secondHop (2, waives::spectrogram::hopSize);
        fillWithSine (secondHop, 500.0, sampleRate);
        processAll (*processor, secondHop);

        check (processor->pullFrame (bins), "overlapping frames give one column per hop");
    }

    //--------------------------------------------------------------------------
    // Display tilt lifts the high end around 1 kHz.
    {
        auto flatProcessor = makeProcessor();
        auto tiltedProcessor = makeProcessor();
        setParameterValue (*flatProcessor, ParamIDs::tilt, 0.0f);
        setParameterValue (*tiltedProcessor, ParamIDs::tilt, 6.0f);

        auto input = makeSine (4000.0, 1.0, 0.5);

        auto flatInput = input;
        processAll (*flatProcessor, flatInput);
        auto tiltedInput = input;
        processAll (*tiltedProcessor, tiltedInput);

        Bins flatBins {};
        Bins tiltedBins {};

        const auto peak = pullPeakBin (*flatProcessor, flatBins);
        pullPeakBin (*tiltedProcessor, tiltedBins);

        const auto difference = tiltedBins[(size_t) peak] - flatBins[(size_t) peak];

        // 6 dB/oct over two octaves above 1 kHz is 12 dB.
        check (std::abs (difference - 12.0) < 2.0,
               "6 dB/oct tilt adds about 12 dB at 4 kHz");
    }

    //--------------------------------------------------------------------------
    // Silence stays at the floor instead of producing garbage.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::tilt, 0.0f);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.5));
        silence.clear();
        processAll (*processor, silence);

        Bins bins {};
        const auto peak = pullPeakBin (*processor, bins);

        check (bins[(size_t) peak] <= -90.0f, "silence stays at the display floor");
    }

    //--------------------------------------------------------------------------
    // Mono input is analysed without failing.
    {
        auto processor = makeProcessor (sampleRate, 1);

        juce::AudioBuffer<float> mono (1, (int) sampleRate);
        fillWithSine (mono, 2000.0, sampleRate);
        mono.applyGain (0.5f);
        processAll (*processor, mono);

        Bins bins {};
        const auto peak = pullPeakBin (*processor, bins);

        check (std::abs (binToHz (peak) - 2000.0) < 80.0,
               "mono input peaks in the bin around 2 kHz");
    }

    //--------------------------------------------------------------------------
    // A 96 kHz session maps bins with its own sample rate.
    {
        auto processor = makeProcessor (96000.0);
        setParameterValue (*processor, ParamIDs::tilt, 0.0f);

        auto input = makeSine (1000.0, 1.0, 0.5, 96000.0);
        processAll (*processor, input);

        Bins bins {};
        const auto peak = pullPeakBin (*processor, bins);

        check (std::abs (binToHz (peak, 96000.0) - 1000.0) < 60.0,
               "1 kHz is found at 96 kHz");
    }

    //--------------------------------------------------------------------------
    // The waterfall restarts cleanly when the host re-prepares.
    {
        auto processor = makeProcessor();

        auto input = makeSine (3000.0, 0.5, 0.5);
        processAll (*processor, input);

        processor->prepareToPlay (sampleRate, blockSize);

        Bins bins {};

        check (! processor->pullFrame (bins),
               "prepareToPlay drops the buffered audio");
    }

    //--------------------------------------------------------------------------
    // Parameter state survives a save/load round trip.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::tilt, 7.0f);
        setParameterValue (*processor, ParamIDs::range, 48.0f);
        setParameterValue (*processor, ParamIDs::speed, 12.0f);
        setParameterValue (*processor, ParamIDs::freeze, 1.0f);

        juce::MemoryBlock state;
        processor->getStateInformation (state);

        auto restored = makeProcessor();
        restored->setStateInformation (state.getData(), (int) state.getSize());

        const auto readBack = [&restored] (const char* id)
        {
            auto* parameter = restored->getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (readBack (ParamIDs::tilt) - 7.0f) < 0.01f,
               "tilt survives the state round trip");
        check (std::abs (readBack (ParamIDs::range) - 48.0f) < 0.01f,
               "range survives the state round trip");
        check (std::abs (readBack (ParamIDs::speed) - 12.0f) < 0.01f,
               "speed survives the state round trip");
        check (readBack (ParamIDs::freeze) > 0.5f,
               "freeze survives the state round trip");
    }

    return report();
}
