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

    void setParameterValue (MyFirstBinauralPannerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstBinauralPannerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstBinauralPannerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        if (amplitude != 1.0f)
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

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int index = 0;
        auto peak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = std::abs (buffer.getSample (channel, i));

            if (value > peak)
            {
                peak = value;
                index = i;
            }
        }

        return index;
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
    // Dead centre at the listener is an exact, uncoloured pass at -3 dB per
    // ear: the equal-power pan law splits the mono centre evenly.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 0.0f);
        setParameterValue (processor, ParamIDs::distance, 0.0f);
        setParameterValue (processor, ParamIDs::air, 50.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto leftGainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);
        const auto rightGainDb = tailRmsDb (buffer, 1) - tailRmsDb (reference, 1);

        check (std::abs (leftGainDb + 3.0103) < 0.05,
               "the centre sits at -3 dB per ear");
        check (std::abs (leftGainDb - rightGainDb) < 1.0e-4,
               "both ears receive the same signal at the centre");

        juce::AudioBuffer<float> leftCopy (1, buffer.getNumSamples());
        juce::AudioBuffer<float> rightCopy (1, buffer.getNumSamples());
        leftCopy.copyFrom (0, 0, buffer, 0, 0, buffer.getNumSamples());
        rightCopy.copyFrom (0, 0, buffer, 1, 0, buffer.getNumSamples());

        check (buffersMatch (leftCopy, rightCopy),
               "the two ears are bit-identical at the centre");
    }

    //==========================================================================
    // A source hard right reaches the right ear at full level and the left ear
    // 18 dB down, which is the head-shadow floor.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 90.0f);
        setParameterValue (processor, ParamIDs::distance, 0.0f);
        setParameterValue (processor, ParamIDs::air, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto rightGainDb = tailRmsDb (buffer, 1) - tailRmsDb (reference, 1);
        const auto shadowDb = tailRmsDb (buffer, 0) - tailRmsDb (buffer, 1);

        check (std::abs (rightGainDb) < 0.05,
               "a hard-right source keeps the right ear at unity");
        check (shadowDb > -18.5 && shadowDb < -17.5,
               "the far ear is about 18 dB down");
    }

    //==========================================================================
    // The sign of the azimuth swaps the ears.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, -90.0f);
        setParameterValue (processor, ParamIDs::air, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto leftGainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);
        const auto shadowDb = tailRmsDb (buffer, 1) - tailRmsDb (buffer, 0);

        check (std::abs (leftGainDb) < 0.05,
               "a hard-left source keeps the left ear at unity");
        check (shadowDb > -18.5 && shadowDb < -17.5,
               "the right ear is the shadowed one at hard left");
    }

    //==========================================================================
    // Interaural time difference: the far ear arrives later. With air damping
    // off the impulse keeps its shape, so the peak sample is the delay.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 90.0f);
        setParameterValue (processor, ParamIDs::distance, 0.0f);
        setParameterValue (processor, ParamIDs::air, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);

        processAll (processor, buffer);

        const auto rightPeak = peakIndex (buffer, 1);
        const auto leftPeak = peakIndex (buffer, 0);

        check (rightPeak < 2, "the near ear hears the impulse first");
        check (leftPeak > rightPeak + 20,
               "the far ear is delayed by about 0.65 ms (31 samples at 48 kHz)");
    }

    //==========================================================================
    // Distance: 10 m is 1/11 in amplitude, about -20.8 dB, and delays both
    // ears by the time the sound takes to travel there.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 0.0f);
        setParameterValue (processor, ParamIDs::distance, 10.0f);
        setParameterValue (processor, ParamIDs::air, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (440.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);
        const auto expected = -3.0103 - 20.8279;

        check (std::abs (gainDb - expected) < 0.2,
               "10 m costs about 20.8 dB on top of the centre split");
    }

    //==========================================================================
    // Air damping darkens the shadowed ear without touching the near ear.
    {
        MyFirstBinauralPannerAudioProcessor dry;
        MyFirstBinauralPannerAudioProcessor damped;
        prepare (dry);
        prepare (damped);

        for (auto* processor : { &dry, &damped })
        {
            setParameterValue (*processor, ParamIDs::azimuth, 90.0f);
            setParameterValue (*processor, ParamIDs::distance, 0.0f);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
        }

        setParameterValue (dry, ParamIDs::air, 0.0f);
        setParameterValue (damped, ParamIDs::air, 100.0f);

        // 8 kHz is where the head shadow bites.
        auto dryBuffer = makeSine (8000.0, 1.0);
        auto dampedBuffer = dryBuffer;

        processAll (dry, dryBuffer);
        processAll (damped, dampedBuffer);

        const auto dryShadow = tailRmsDb (dryBuffer, 0) - tailRmsDb (dryBuffer, 1);
        const auto dampedShadow = tailRmsDb (dampedBuffer, 0) - tailRmsDb (dampedBuffer, 1);

        check (dampedShadow < dryShadow - 1.0,
               "air damping pushes the shadowed ear further down at 8 kHz");
    }

    //==========================================================================
    // Mix at 0 % is the dry signal, even with a hard pan.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 70.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 70.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 70.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // Silence in, silence out: no state runs away when there is nothing to pan.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 48000);
        buffer.clear();

        processAll (processor, buffer);

        check (allFinite (buffer), "silence stays finite");
        check (buffer.getMagnitude (0, buffer.getNumSamples()) < 1.0e-9f,
               "silence stays silent");
    }

    //==========================================================================
    // A mono bus is summed to one ear pair and keeps the centre level.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor, 1);

        setParameterValue (processor, ParamIDs::azimuth, 0.0f);
        setParameterValue (processor, ParamIDs::air, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (allFinite (buffer), "the mono layout stays finite");
        check (std::abs (gainDb + 3.0103) < 0.1,
               "the mono centre keeps the same -3 dB level");
    }

    //==========================================================================
    // 96 kHz: the delay line is sized from the session rate, not a constant.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        processor.setPlayConfigDetails (2, 2, 96000.0, blockSize);
        processor.prepareToPlay (96000.0, blockSize);

        setParameterValue (processor, ParamIDs::azimuth, 90.0f);
        setParameterValue (processor, ParamIDs::distance, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> buffer (2, 96000);
        fillWithSine (buffer, 440.0, 96000.0);

        processAll (processor, buffer);

        check (allFinite (buffer), "96 kHz with the longest distance stays finite");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstBinauralPannerAudioProcessor processor;

        for (const auto* id : { ParamIDs::azimuth, ParamIDs::distance })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 12.34f, -45.6f, 90.0f, 20.0f })
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstBinauralPannerAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::azimuth, 35.0f);
        setParameterValue (processor, ParamIDs::distance, 4.5f);
        setParameterValue (processor, ParamIDs::air, 20.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstBinauralPannerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* azimuth = restored.getValueTreeState().getParameter (ParamIDs::azimuth);
        auto* distance = restored.getValueTreeState().getParameter (ParamIDs::distance);

        check (std::abs (azimuth->convertFrom0to1 (azimuth->getValue()) - 35.0f) < 0.1f,
               "the azimuth survives a state round-trip");
        check (std::abs (distance->convertFrom0to1 (distance->getValue()) - 4.5f) < 0.1f,
               "the distance survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstBinauralPannerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstBinauralPannerAudioProcessorEditor> editor (
            static_cast<MyFirstBinauralPannerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 420);

            auto* azimuthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("azimuthSlider"));
            auto* distanceSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("distanceSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (azimuthSlider != nullptr && distanceSlider != nullptr && mixSlider != nullptr,
                   "the azimuth, distance and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 420,
                   "640x420 is the smallest size the layout allows");

            if (azimuthSlider != nullptr && distanceSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::azimuth, 42.5f);
                setParameterValue (editorProcessor, ParamIDs::distance, 7.25f);

                check (std::abs (azimuthSlider->getValue() - 42.5) < 0.01,
                       "the azimuth parameter reaches its knob");
                check (std::abs (distanceSlider->getValue() - 7.25) < 0.01,
                       "the distance parameter reaches its knob");

                check (! azimuthSlider->getBounds().intersects (distanceSlider->getBounds())
                           && ! distanceSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
