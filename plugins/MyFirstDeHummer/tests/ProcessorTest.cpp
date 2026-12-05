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

    void setParameterValue (MyFirstDeHummerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeHummerAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeHummerAudioProcessor& processor,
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

    void configure (MyFirstDeHummerAudioProcessor& processor,
                    int mainsIndex,
                    int harmonics,
                    float q,
                    float depth,
                    bool bypassed = false)
    {
        setParameterValue (processor, ParamIDs::mains, (float) mainsIndex);
        setParameterValue (processor, ParamIDs::harmonics, (float) harmonics);
        setParameterValue (processor, ParamIDs::q, q);
        setParameterValue (processor, ParamIDs::depth, depth);
        setParameterValue (processor, ParamIDs::bypass, bypassed ? 1.0f : 0.0f);
    }
}

int main()
{
    //==========================================================================
    // Depth 0 % is the dry signal, even though the notch filters still run.
    {
        MyFirstDeHummerAudioProcessor processor;
        configure (processor, 0, 8, 30.0f, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "depth 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // The 50 Hz fundamental has to disappear. A pure 50 Hz tone is the worst
    // case for a notch: its steady state is the zero of the filter.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 4, 30.0f, 100.0f);

        auto buffer = makeSine (50.0, 3.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 20.0, "a 50 Hz tone is removed by more than 20 dB");
    }

    //==========================================================================
    // Selecting 60 Hz moves every notch, so 60 Hz is removed and 50 Hz is not.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 1, 4, 30.0f, 100.0f);

        auto hum = makeSine (60.0, 3.0);
        const auto humReference = hum;
        processAll (processor, hum);

        const auto reduction = tailRmsDb (humReference, 0) - tailRmsDb (hum, 0);

        check (reduction > 20.0, "the 60 Hz setting removes a 60 Hz tone");
    }

    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 1, 4, 30.0f, 100.0f);

        auto tone = makeSine (50.0, 1.0);
        const auto reference = tone;
        processAll (processor, tone);

        const auto gainDb = tailRmsDb (tone, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb) < 0.1, "the 60 Hz setting leaves a 50 Hz tone alone");
    }

    //==========================================================================
    // A 1 kHz tone is far above the notch bank and must pass untouched.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 4, 30.0f, 100.0f);

        auto buffer = makeSine (1000.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb) < 0.1, "a 1 kHz tone passes the notch bank unchanged");
    }

    //==========================================================================
    // The harmonic count decides how deep the comb reaches: the 3rd harmonic
    // of 50 Hz survives one notch but not four.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 1, 30.0f, 100.0f);

        auto buffer = makeSine (150.0, 1.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto gainDb = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gainDb) < 0.2, "one harmonic leaves the 3rd harmonic untouched");
    }

    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 4, 30.0f, 100.0f);

        auto buffer = makeSine (150.0, 1.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 15.0, "four harmonics remove the 3rd harmonic");
    }

    //==========================================================================
    // Both bypass paths return the dry signal.
    {
        MyFirstDeHummerAudioProcessor processor;
        configure (processor, 0, 4, 30.0f, 100.0f, true);
        prepare (processor);

        auto buffer = makeSine (50.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 4, 30.0f, 100.0f, false);

        auto buffer = makeSine (50.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        const auto difference = std::abs (tailRmsDb (buffer, 0) - tailRmsDb (reference, 0));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // The meter reports the attenuation and clears when read.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 0, 4, 30.0f, 100.0f);

        auto buffer = makeSine (50.0, 1.0);
        processAll (processor, buffer);

        check (processor.getHumReductionDb() > 3.0f, "the meter reports the hum reduction");
        check (std::abs (processor.getHumReductionDb()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDeHummerAudioProcessor processor;
        prepare (processor);
        configure (processor, 1, 6, 15.0f, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeHummerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* mains = restored.getValueTreeState().getParameter (ParamIDs::mains);
        auto* harmonics = restored.getValueTreeState().getParameter (ParamIDs::harmonics);
        auto* q = restored.getValueTreeState().getParameter (ParamIDs::q);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);

        check (std::abs (mains->convertFrom0to1 (mains->getValue()) - 1.0f) < 0.1f,
               "the mains frequency survives a state round-trip");
        check (std::abs (harmonics->convertFrom0to1 (harmonics->getValue()) - 6.0f) < 0.1f,
               "the harmonic count survives a state round-trip");
        check (std::abs (q->convertFrom0to1 (q->getValue()) - 15.0f) < 0.1f,
               "the Q survives a state round-trip");
        check (std::abs (depth->convertFrom0to1 (depth->getValue()) - 70.0f) < 0.1f,
               "the depth survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDeHummerAudioProcessor processor;

        for (const auto* id : { ParamIDs::q, ParamIDs::depth })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 0.0f, 1.0f, 2.5f, 10.0f, 30.0f, 59.9f, 100.0f })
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
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide with each other at the smallest allowed size.
    {
        MyFirstDeHummerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDeHummerAudioProcessorEditor> editor (
            static_cast<MyFirstDeHummerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 360);

            auto* harmonicsSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("harmonicsSlider"));
            auto* qSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("qSlider"));
            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* mainsBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("mainsBox"));

            check (harmonicsSlider != nullptr && qSlider != nullptr && depthSlider != nullptr,
                   "the harmonics, Q and depth knobs are there");
            check (mainsBox != nullptr && mainsBox->getNumItems() == 2,
                   "the mains selector offers 50 Hz and 60 Hz");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 360,
                   "640x360 is the smallest size the layout allows");

            if (harmonicsSlider != nullptr && qSlider != nullptr && depthSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::harmonics, 7.0f);
                setParameterValue (editorProcessor, ParamIDs::q, 12.5f);

                check (std::abs (harmonicsSlider->getValue() - 7.0) < 0.01,
                       "the harmonic count reaches its knob");
                check (std::abs (qSlider->getValue() - 12.5) < 0.01,
                       "the Q parameter reaches its knob");

                check (! harmonicsSlider->getBounds().intersects (qSlider->getBounds())
                           && ! qSlider->getBounds().intersects (depthSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
