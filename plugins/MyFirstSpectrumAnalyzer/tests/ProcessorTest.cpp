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

    void setParameterValue (MyFirstSpectrumAnalyzerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    std::unique_ptr<MyFirstSpectrumAnalyzerAudioProcessor> makeProcessor (double rate = sampleRate,
                                                                         int channels = 2)
    {
        auto processor = std::make_unique<MyFirstSpectrumAnalyzerAudioProcessor>();
        processor->setPlayConfigDetails (channels, channels, rate, blockSize);
        processor->prepareToPlay (rate, blockSize);
        return processor;
    }

    void processAll (MyFirstSpectrumAnalyzerAudioProcessor& processor,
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

    // Pulls until the analyzer has a frame; returns the peak bin index.
    int findPeakBin (MyFirstSpectrumAnalyzerAudioProcessor& processor,
                     std::array<float, waives::spectrum::numBins>& bins)
    {
        for (int attempt = 0; attempt < 8; ++attempt)
            if (processor.pullSpectrum (bins))
                break;

        auto peakIndex = 0;
        auto peakDb = bins[0];

        for (int i = 1; i < (int) bins.size(); ++i)
        {
            if (bins[(size_t) i] > peakDb)
            {
                peakDb = bins[(size_t) i];
                peakIndex = i;
            }
        }

        return peakIndex;
    }

    double binToHz (int bin, double rate = sampleRate)
    {
        return (double) bin * rate / (double) waives::spectrum::fftSize;
    }
}

int main()
{
    //--------------------------------------------------------------------------
    // The audio path is untouched: the analyzer only listens.
    {
        auto processor = makeProcessor();

        auto input = makeSine (440.0, 0.5, 0.3);
        auto processed = input;
        processAll (*processor, processed);

        check (buffersMatch (input, processed), "processBlock leaves the audio bit-exact");
    }

    //--------------------------------------------------------------------------
    // A 1 kHz tone shows up in the right bin.
    {
        auto processor = makeProcessor();

        auto input = makeSine (1000.0, 1.0, 0.5);
        processAll (*processor, input);

        std::array<float, waives::spectrum::numBins> bins {};
        const auto peak = findPeakBin (*processor, bins);
        const auto peakHz = binToHz (peak);

        check (std::abs (peakHz - 1000.0) < 60.0,
               "1 kHz input peaks in the bin around 1 kHz");
    }

    //--------------------------------------------------------------------------
    // Display tilt lifts the high end around 1 kHz.
    {
        auto flatProcessor = makeProcessor();
        auto tiltedProcessor = makeProcessor();
        setParameterValue (*tiltedProcessor, ParamIDs::tilt, 6.0f);
        setParameterValue (*tiltedProcessor, ParamIDs::smoothing, 0.0f);
        setParameterValue (*flatProcessor, ParamIDs::tilt, 0.0f);
        setParameterValue (*flatProcessor, ParamIDs::smoothing, 0.0f);

        auto input = makeSine (4000.0, 1.0, 0.5);

        auto flatInput = input;
        processAll (*flatProcessor, flatInput);
        auto tiltedInput = input;
        processAll (*tiltedProcessor, tiltedInput);

        std::array<float, waives::spectrum::numBins> flatBins {};
        std::array<float, waives::spectrum::numBins> tiltedBins {};

        const auto peak = findPeakBin (*flatProcessor, flatBins);
        findPeakBin (*tiltedProcessor, tiltedBins);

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

        std::array<float, waives::spectrum::numBins> bins {};
        const auto peak = findPeakBin (*processor, bins);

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

        std::array<float, waives::spectrum::numBins> bins {};
        const auto peak = findPeakBin (*processor, bins);

        check (std::abs (binToHz (peak) - 2000.0) < 80.0,
               "mono input peaks in the bin around 2 kHz");
    }

    //--------------------------------------------------------------------------
    // A 96 kHz session maps bins with its own sample rate.
    {
        auto processor = makeProcessor (96000.0);

        auto input = makeSine (1000.0, 1.0, 0.5, 96000.0);
        processAll (*processor, input);

        std::array<float, waives::spectrum::numBins> bins {};
        const auto peak = findPeakBin (*processor, bins);

        check (std::abs (binToHz (peak, 96000.0) - 1000.0) < 60.0,
               "1 kHz is found at 96 kHz");
    }

    //--------------------------------------------------------------------------
    // Parameter state survives a save/load round trip.
    {
        auto processor = makeProcessor();
        setParameterValue (*processor, ParamIDs::tilt, 7.0f);
        setParameterValue (*processor, ParamIDs::smoothing, 20.0f);
        setParameterValue (*processor, ParamIDs::peakHold, 1.0f);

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
        check (std::abs (readBack (ParamIDs::smoothing) - 20.0f) < 0.01f,
               "smoothing survives the state round trip");
        check (readBack (ParamIDs::peakHold) > 0.5f,
               "peak hold survives the state round trip");
    }

    return report();
}
