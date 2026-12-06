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

    void setParameterValue (MyFirstMidSideEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstMidSideEQAudioProcessor& processor,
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

    // Mid content: both channels identical. Side content: the right channel is
    // the inverse of the left.
    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       bool sideContent = false, double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);

        if (sideContent)
            buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);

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

    // Steady-state gain applied to a sine, measured over the second half so the
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    void setFlat (MyFirstMidSideEQAudioProcessor& processor)
    {
        for (const auto* id : { ParamIDs::midLow, ParamIDs::midHigh,
                                ParamIDs::sideLow, ParamIDs::sideHigh })
            setParameterValue (processor, id, 0.0f);
    }

    double measureGainDb (float midLow, float midHigh, float sideLow, float sideHigh,
                          float hinge, double frequency, bool sideContent, int channel = 0)
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, midLow);
        setParameterValue (processor, ParamIDs::midHigh, midHigh);
        setParameterValue (processor, ParamIDs::sideLow, sideLow);
        setParameterValue (processor, ParamIDs::sideHigh, sideHigh);
        setParameterValue (processor, ParamIDs::midFrequency, hinge);
        setParameterValue (processor, ParamIDs::sideFrequency, hinge);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, 0.25f, sideContent);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, channel);
    }
}

int main()
{
    //==========================================================================
    // Every shelf at 0 dB is exactly identity, encode/decode included.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midFrequency, 1000.0f);
        setParameterValue (processor, ParamIDs::sideFrequency, 1000.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "flat shelves are a bit-exact pass-through");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 9.0f);
        setParameterValue (processor, ParamIDs::sideHigh, -9.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.2f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() passes the signal through");
    }

    //==========================================================================
    // The mid low shelf only touches the low end of the mid signal.
    {
        const auto low  = measureGainDb (12.0f, 0.0f, 0.0f, 0.0f, 1000.0f, 60.0, false);
        const auto high = measureGainDb (12.0f, 0.0f, 0.0f, 0.0f, 1000.0f, 8000.0, false);

        check (low > 10.0 && low < 13.0, "a +12 dB mid low shelf lifts 60 Hz by about 12 dB");
        check (std::abs (high) < 0.6, "the same shelf leaves 8 kHz alone");
    }

    //==========================================================================
    // The side high shelf only touches the top of the side signal.
    {
        const auto high = measureGainDb (0.0f, 0.0f, 0.0f, 12.0f, 1000.0f, 8000.0, true);
        const auto low  = measureGainDb (0.0f, 0.0f, 0.0f, 12.0f, 1000.0f, 60.0, true);

        check (high > 10.0 && high < 13.0, "a +12 dB side high shelf lifts 8 kHz side content");
        check (std::abs (low) < 0.6, "the same shelf leaves 60 Hz side content alone");
    }

    //==========================================================================
    // Mid and side are independent: a pure mid signal ignores the side shelves.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 0.0f);
        setParameterValue (processor, ParamIDs::midHigh, 0.0f);
        setParameterValue (processor, ParamIDs::sideLow, 12.0f);
        setParameterValue (processor, ParamIDs::sideHigh, 12.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.3f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "side shelves do not touch a pure mid signal");
    }

    //==========================================================================
    // A pure side signal is shaped by the side shelves alone.
    {
        const auto gain = measureGainDb (12.0f, 12.0f, 0.0f, 0.0f, 1000.0f, 1000.0, true);
        const auto otherChannel = measureGainDb (12.0f, 12.0f, 0.0f, 0.0f, 1000.0f, 1000.0,
                                                 true, 1);

        check (std::abs (gain) < 0.6, "mid shelves do not touch a pure side signal");
        check (std::abs (otherChannel) < 0.6, "the right channel is shaped the same way");
    }

    //==========================================================================
    // The output trim is independent of the shelves.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::output, -6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > -6.1 && gain < -5.9, "output -6 dB removes exactly 6 dB");
    }

    //==========================================================================
    // Mono is supported and shaped as mid.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 12.0f);
        setParameterValue (processor, ParamIDs::midFrequency, 1000.0f);
        setParameterValue (processor, ParamIDs::sideHigh, 12.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 60.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 10.0 && gain < 13.0, "mono input is treated as mid and boosted");
    }

    //==========================================================================
    // Silence stays silent and finite.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 12.0f);
        setParameterValue (processor, ParamIDs::sideHigh, 12.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Moving the hinge while audio runs must not ring or blow up.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 12.0f);
        setParameterValue (processor, ParamIDs::midHigh, 12.0f);
        setParameterValue (processor, ParamIDs::sideLow, 12.0f);
        setParameterValue (processor, ParamIDs::sideHigh, 12.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.2f);

        juce::MidiBuffer midi;
        float peak = 0.0f;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto hinge = ((start / blockSize) % 2 == 0) ? 150.0f : 6000.0f;
            setParameterValue (processor, ParamIDs::midFrequency, hinge);
            setParameterValue (processor, ParamIDs::sideFrequency, hinge);

            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            processor.processBlock (view, midi);

            for (int channel = 0; channel < view.getNumChannels(); ++channel)
                for (int i = 0; i < view.getNumSamples(); ++i)
                    peak = juce::jmax (peak, std::abs (view.getSample (channel, i)));
        }

        check (std::isfinite (peak) && peak < 4.0f, "rapid retuning stays finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLow, 6.0f);
        setParameterValue (processor, ParamIDs::sideHigh, -9.0f);
        setParameterValue (processor, ParamIDs::midFrequency, 2500.0f);
        setParameterValue (processor, ParamIDs::sideFrequency, 400.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMidSideEQAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        auto* midLow = apvts.getParameter (ParamIDs::midLow);
        auto* sideHigh = apvts.getParameter (ParamIDs::sideHigh);
        auto* midFrequency = apvts.getParameter (ParamIDs::midFrequency);
        auto* sideFrequency = apvts.getParameter (ParamIDs::sideFrequency);

        check (std::abs (midLow->convertFrom0to1 (midLow->getValue()) - 6.0f) < 0.05f,
               "the mid low gain survives a state round-trip");
        check (std::abs (sideHigh->convertFrom0to1 (sideHigh->getValue()) + 9.0f) < 0.05f,
               "the side high gain survives a state round-trip");
        check (std::abs (midFrequency->convertFrom0to1 (midFrequency->getValue()) - 2500.0f) < 1.0f,
               "the mid hinge survives a state round-trip");
        check (std::abs (sideFrequency->convertFrom0to1 (sideFrequency->getValue()) - 400.0f) < 1.0f,
               "the side hinge survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMidSideEQAudioProcessor processor;

        for (const auto* id : { ParamIDs::midLow, ParamIDs::midHigh, ParamIDs::sideLow,
                                ParamIDs::sideHigh, ParamIDs::midFrequency,
                                ParamIDs::sideFrequency, ParamIDs::output })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const auto first = parameter->getText (value, 32);
                const auto second = parameter->getText (parameter->getValueForText (first), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // Editor smoke test: the controls exist and point at their parameters.
    {
        MyFirstMidSideEQAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMidSideEQAudioProcessorEditor> editor (
            static_cast<MyFirstMidSideEQAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 430);

            auto* midLowSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("midLowSlider"));
            auto* sideHighSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sideHighSlider"));
            auto* midFrequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("midFrequencySlider"));

            check (midLowSlider != nullptr && sideHighSlider != nullptr
                       && midFrequencySlider != nullptr,
                   "the mid and side knobs are there");

            check (editor->getWidth() == 640 && editor->getHeight() == 430,
                   "the editor respects the smallest allowed size");
        }
    }

    return report();
}
