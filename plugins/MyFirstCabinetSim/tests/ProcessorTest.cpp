// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstCabinetSimAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCabinetSimAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstCabinetSimAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    bool matchesFrom (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b,
                      int start, float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = start; i < a.getNumSamples(); ++i)
            {
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;

                if (std::abs (left[i] - right[i]) > tolerance)
                    return false;
            }
        }

        return true;
    }

    double measureGainDb (int model, float mic, float drive, float output,
                          double frequency)
    {
        MyFirstCabinetSimAudioProcessor processor;
        setParameterValue (processor, ParamIDs::model, (float) model);
        setParameterValue (processor, ParamIDs::mic, mic);
        setParameterValue (processor, ParamIDs::drive, drive);
        setParameterValue (processor, ParamIDs::output, output);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % is the dry signal, exactly.
    {
        MyFirstCabinetSimAudioProcessor processor;
        setParameterValue (processor, ParamIDs::model, 0.0f);
        setParameterValue (processor, ParamIDs::mic, 50.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (reference, buffer), "Mix 0 % is an exact pass-through");
    }

    //==========================================================================
    // The parameter bypass and the host bypass both return the dry signal.
    {
        MyFirstCabinetSimAudioProcessor processor;
        setParameterValue (processor, ParamIDs::model, 1.0f);
        setParameterValue (processor, ParamIDs::mic, 20.0f);
        setParameterValue (processor, ParamIDs::drive, 12.0f);
        setParameterValue (processor, ParamIDs::output, 3.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (reference, buffer), "Bypass parameter is an exact pass-through");
    }
    {
        MyFirstCabinetSimAudioProcessor processor;
        setParameterValue (processor, ParamIDs::model, 2.0f);
        setParameterValue (processor, ParamIDs::mic, 80.0f);
        setParameterValue (processor, ParamIDs::drive, 6.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The first 20 ms crossfade from wet to dry; the rest must match.
        check (matchesFrom (reference, buffer, 4800), "Host bypass returns the dry signal");
    }

    //==========================================================================
    // Output trim is a plain gain after the cabinet.
    {
        const auto flat = measureGainDb (0, 50.0f, 0.0f, 0.0f, 1000.0);
        const auto boosted = measureGainDb (0, 50.0f, 0.0f, 6.0206f, 1000.0);

        check (std::abs ((boosted - flat) - 6.0206) < 0.05,
               "Output trim adds 6 dB");
    }

    //==========================================================================
    // The cabinet is a band-pass shape: low and high edges are rolled off.
    {
        const auto lowGain = measureGainDb (0, 50.0f, 0.0f, 0.0f, 30.0);
        const auto midGain = measureGainDb (0, 50.0f, 0.0f, 0.0f, 1000.0);
        const auto highGain = measureGainDb (0, 50.0f, 0.0f, 0.0f, 12000.0);

        check (lowGain < midGain - 6.0, "30 Hz is rolled off by the cabinet");
        check (highGain < midGain - 6.0, "12 kHz is rolled off by the cabinet");
        check (std::abs (midGain) < 3.0, "1 kHz stays close to unity");
    }

    //==========================================================================
    // A bass cab keeps more of the low end than a closed 4x12.
    {
        const auto bassCab = measureGainDb (3, 50.0f, 0.0f, 0.0f, 50.0);
        const auto guitarCab = measureGainDb (2, 50.0f, 0.0f, 0.0f, 50.0);

        check (bassCab > guitarCab + 3.0, "1x15 Bass retains more 50 Hz than 4x12");
    }

    //==========================================================================
    // Drive saturates the input before the speaker model.
    {
        MyFirstCabinetSimAudioProcessor clean;
        setParameterValue (clean, ParamIDs::model, 0.0f);
        setParameterValue (clean, ParamIDs::mic, 50.0f);
        setParameterValue (clean, ParamIDs::drive, 0.0f);
        setParameterValue (clean, ParamIDs::output, 0.0f);
        setParameterValue (clean, ParamIDs::mix, 100.0f);
        setParameterValue (clean, ParamIDs::bypass, 0.0f);
        prepare (clean);

        auto cleanBuffer = makeSine (100.0, 0.5, 0.8f);
        const auto reference = cleanBuffer;
        processAll (clean, cleanBuffer);

        MyFirstCabinetSimAudioProcessor driven;
        setParameterValue (driven, ParamIDs::model, 0.0f);
        setParameterValue (driven, ParamIDs::mic, 50.0f);
        setParameterValue (driven, ParamIDs::drive, 18.0f);
        setParameterValue (driven, ParamIDs::output, 0.0f);
        setParameterValue (driven, ParamIDs::mix, 100.0f);
        setParameterValue (driven, ParamIDs::bypass, 0.0f);
        prepare (driven);

        auto drivenBuffer = reference;
        processAll (driven, drivenBuffer);

        check (rmsDb (drivenBuffer, 0, 12000, 12000) < rmsDb (cleanBuffer, 0, 12000, 12000) - 6.0,
               "Drive 18 dB compresses the peaks");
        check (std::isfinite (drivenBuffer.getRMSLevel (0, 0, drivenBuffer.getNumSamples())),
               "Driven output stays finite");
    }

    //==========================================================================
    // Channels are processed independently: silence in, silence out.
    {
        MyFirstCabinetSimAudioProcessor processor;
        setParameterValue (processor, ParamIDs::model, 2.0f);
        setParameterValue (processor, ParamIDs::mic, 50.0f);
        setParameterValue (processor, ParamIDs::drive, 6.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4800);
        buffer.clear();
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.clear (1, 0, buffer.getNumSamples());

        processAll (processor, buffer);

        check (buffer.getMagnitude (1, 0, buffer.getNumSamples()) < 1.0e-7f,
               "A silent channel stays silent");
    }

    //==========================================================================
    // State round-trip keeps every parameter.
    {
        MyFirstCabinetSimAudioProcessor source;
        setParameterValue (source, ParamIDs::model, 2.0f);
        setParameterValue (source, ParamIDs::mic, 75.0f);
        setParameterValue (source, ParamIDs::drive, 12.0f);
        setParameterValue (source, ParamIDs::output, -3.0f);
        setParameterValue (source, ParamIDs::mix, 60.0f);
        setParameterValue (source, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstCabinetSimAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const char* ids[] = { ParamIDs::model, ParamIDs::mic, ParamIDs::drive,
                              ParamIDs::output, ParamIDs::mix, ParamIDs::bypass };
        bool same = true;

        for (const auto* id : ids)
        {
            const auto* original = source.getValueTreeState().getParameter (id);
            const auto* copy = restored.getValueTreeState().getParameter (id);
            same = same && std::abs (original->getValue() - copy->getValue()) < 1.0e-6f;
        }

        check (same, "State save and restore keeps every parameter");
    }

    //==========================================================================
    // The editor can be created and the model list is complete.
    {
        MyFirstCabinetSimAudioProcessor processor;

        if (auto* model = processor.getValueTreeState().getParameter (ParamIDs::model))
            check (model->getAllValueStrings().size()
                       == MyFirstCabinetSimAudioProcessor::numCabinetModels,
                   "Every cabinet model has a choice name");

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr, "The editor can be created");
    }

    return report();
}
