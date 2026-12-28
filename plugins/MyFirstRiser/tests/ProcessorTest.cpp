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

    void setParameterValue (MyFirstRiserAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstRiserAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstRiserAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false,
                     int chunk = blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunk)
        {
            const auto length = juce::jmin (chunk, buffer.getNumSamples() - start);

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

    juce::AudioBuffer<float> makeRiserBuffer (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        return buffer;
    }

    float rmsOfRange (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
            sum += (double) buffer.getSample (0, start + i) * (double) buffer.getSample (0, start + i);

        return (float) std::sqrt (sum / juce::jmax (1, length));
    }

    float maxDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        float worst = 0.0f;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = 0; i < a.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (channel, i)
                                                     - b.getSample (channel, i)));

        return worst;
    }

    void checkPassThrough (const char* what, MyFirstRiserAudioProcessor& processor,
                           bool hostBypass)
    {
        juce::AudioBuffer<float> warmUp = makeSine (220.0, 0.5, 0.4);
        processAll (processor, warmUp, hostBypass);

        auto buffer = makeSine (220.0, 0.1, 0.4);
        const auto reference = buffer;
        processAll (processor, buffer, hostBypass);

        check (buffersMatch (buffer, reference, 1.0e-6f), what);
    }
}

int main()
{
    //==========================================================================
    // The default patch generates a signal instead of passing the input through.
    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0, 0.4);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (maxDifference (buffer, reference) > 1.0e-3f,
               "a fully wet mix replaces the input with the sweep");
        check (processor.getCurrentCutoffHz() > 0.0f, "the sweep reports a cutoff");
        check (std::abs (processor.getCurrentSampleRate() - sampleRate) < 1.0e-9,
               "the sample rate is stored");
    }

    //==========================================================================
    // Mix at 0 % is a bit-exact pass-through, and so is either bypass path.
    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        checkPassThrough ("mix at 0 % passes the input through", processor, false);
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        checkPassThrough ("the bypass parameter passes the input through", processor, false);
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        checkPassThrough ("processBlockBypassed passes the input through", processor, true);
    }

    //==========================================================================
    // Level, stereo width and the tone source.
    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::level, -60.0f);

        auto buffer = makeRiserBuffer (1.0);
        processAll (processor, buffer);

        check (rmsOfRange (buffer, 0, buffer.getNumSamples()) < 1.0e-3f,
               "level at -60 dB makes the generator practically silent");
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::width, 0.0f);

        auto buffer = makeRiserBuffer (1.0);
        processAll (processor, buffer);

        float worst = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));

        check (worst < 1.0e-6f, "width at 0 % keeps both channels identical");
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::width, 100.0f);

        auto buffer = makeRiserBuffer (1.0);
        processAll (processor, buffer);

        float worst = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));

        check (worst > 1.0e-3f, "width at 100 % decorrelates the channels");
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::source, 1.0f);   // Tone
        setParameterValue (processor, ParamIDs::level, -6.0f);

        auto buffer = makeRiserBuffer (1.0);
        processAll (processor, buffer);

        check (rmsOfRange (buffer, 0, buffer.getNumSamples()) > 1.0e-3f,
               "the tone source produces a signal");
    }

    //==========================================================================
    // The sweep climbs from Start to End, and its amplitude swells.
    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 1.0f);          // one cycle per second
        setParameterValue (processor, ParamIDs::startFrequency, 150.0f);
        setParameterValue (processor, ParamIDs::endFrequency, 8000.0f);
        setParameterValue (processor, ParamIDs::shape, 50.0f);         // linear in log frequency

        // A 32-sample chunk makes the reported cutoff land on the chunk start.
        auto buffer = makeRiserBuffer (1.0);
        juce::MidiBuffer midi;

        float firstCutoff = 0.0f;
        float middleCutoff = 0.0f;
        float lastCutoff = 0.0f;

        for (int start = 0; start < buffer.getNumSamples(); start += 32)
        {
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, 32);
            processor.processBlock (view, midi);

            if (start == 0)
                firstCutoff = processor.getCurrentCutoffHz();
            else if (start == 24000)
                middleCutoff = processor.getCurrentCutoffHz();

            lastCutoff = processor.getCurrentCutoffHz();
        }

        check (std::abs (firstCutoff - 150.0f) < 1.5f,
               "the sweep starts at the Start frequency");
        check (std::abs (middleCutoff - 1095.0f) < 40.0f,
               "the sweep is geometric half way through");
        check (std::abs (lastCutoff - 8000.0f) < 200.0f,
               "the sweep reaches the End frequency");
    }

    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 1.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);

        auto buffer = makeRiserBuffer (1.0);
        processAll (processor, buffer);

        const auto startRms = rmsOfRange (buffer, 0, 4800);
        const auto endRms = rmsOfRange (buffer, 43200, 4800);

        check (endRms > 3.0f * startRms, "the sweep swells from silence to full level");
    }

    //==========================================================================
    // Every parameter formats and parses its own text.
    {
        MyFirstRiserAudioProcessor processor;
        const auto& apvts = processor.getValueTreeState();

        struct Case { const char* id; float minimum; float defaultValue; float maximum; };

        const Case cases[] = {
            { ParamIDs::rate,           0.05f, 0.25f, 2.0f },
            { ParamIDs::startFrequency, 20.0f, 150.0f, 2000.0f },
            { ParamIDs::endFrequency,   200.0f, 8000.0f, 20000.0f },
            { ParamIDs::resonance,      0.5f, 3.0f, 12.0f },
            { ParamIDs::shape,          0.0f, 50.0f, 100.0f },
            { ParamIDs::width,          0.0f, 50.0f, 100.0f },
            { ParamIDs::level,          -60.0f, -12.0f, 0.0f },
            { ParamIDs::mix,            0.0f, 100.0f, 100.0f },
        };

        for (const auto& item : cases)
        {
            auto* parameter = apvts.getParameter (item.id);
            const float values[] = { item.minimum, item.defaultValue, item.maximum };

            for (auto value : values)
            {
                const auto text = parameter->getText (parameter->convertTo0to1 (value), 32);
                // getValueForText() hands back a normalised value, not the real one.
                const auto parsed = parameter->convertFrom0to1 (parameter->getValueForText (text));

                check (std::abs (parsed - value) <= juce::jmax (0.01f, std::abs (value) * 0.01f),
                       "the parameter text round-trips");
            }
        }
    }

    //==========================================================================
    // The session state survives a save and reload.
    {
        MyFirstRiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::startFrequency, 400.0f);
        setParameterValue (processor, ParamIDs::endFrequency, 12000.0f);
        setParameterValue (processor, ParamIDs::level, -20.0f);
        setParameterValue (processor, ParamIDs::source, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstRiserAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto textOf = [] (MyFirstRiserAudioProcessor& target, const char* id)
        {
            auto* parameter = target.getValueTreeState().getParameter (id);
            return parameter->getText (parameter->getValue(), 32);
        };

        check (textOf (restored, ParamIDs::startFrequency) == textOf (processor, ParamIDs::startFrequency),
               "the start frequency is restored");
        check (textOf (restored, ParamIDs::endFrequency) == textOf (processor, ParamIDs::endFrequency),
               "the end frequency is restored");
        check (textOf (restored, ParamIDs::source) == textOf (processor, ParamIDs::source),
               "the source choice is restored");
    }

    //==========================================================================
    // The editor builds and exposes its controls.
    {
        MyFirstRiserAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr, "the editor is created");

        if (editor != nullptr)
        {
            check (editor->getWidth() > 0 && editor->getHeight() > 0, "the editor has a size");
            check (editor->findChildWithID ("mixSlider") != nullptr, "the mix knob exists");
            check (editor->findChildWithID ("startFrequencySlider") != nullptr,
                   "the start knob exists");
            check (editor->findChildWithID ("sourceBox") != nullptr, "the source box exists");
            check (editor->findChildWithID ("bypassButton") != nullptr, "the bypass button exists");
        }
    }

    return report();
}
