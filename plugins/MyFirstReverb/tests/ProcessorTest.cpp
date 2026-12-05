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

    void setParameterValue (MyFirstReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstReverbAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstReverbAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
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

    float peak (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getMagnitude (0, buffer.getNumSamples());
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % is the dry signal, even while the network is running.
    {
        MyFirstReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal unchanged");
    }

    //==========================================================================
    // The bypass parameter is its own path and must also be bit-exact.
    {
        MyFirstReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    //==========================================================================
    // The host bypass path crossfades to the dry signal within 20 ms.
    {
        MyFirstReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // An impulse at 100 % wet has to leave an audible tail that stays finite.
    {
        MyFirstReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::damping, 12000.0f);
        setParameterValue (processor, ParamIDs::size, 100.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        prepare (processor);

        auto buffer = makeImpulse (1.0);
        processAll (processor, buffer);

        const auto tailStart = (int) (sampleRate * 0.2);
        const auto tailLength = (int) (sampleRate * 0.3);

        check (rmsDb (buffer, 0, tailStart, tailLength) > -80.0,
               "an impulse leaves a reverb tail after 200 ms");
        check (std::isfinite (peak (buffer)) && peak (buffer) < 2.0f,
               "the wet output stays finite and bounded");
    }

    //==========================================================================
    // Decay controls the tail length: 5 s must still be ringing where 0.4 s is
    // already gone.
    {
        MyFirstReverbAudioProcessor longDecay;
        MyFirstReverbAudioProcessor shortDecay;

        for (auto* processor : { &longDecay, &shortDecay })
        {
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::predelay, 0.0f);
            setParameterValue (*processor, ParamIDs::damping, 12000.0f);
        }

        setParameterValue (longDecay, ParamIDs::decay, 5.0f);
        setParameterValue (shortDecay, ParamIDs::decay, 0.4f);

        for (auto* processor : { &longDecay, &shortDecay })
            prepare (*processor);

        auto longBuffer = makeImpulse (1.0);
        auto shortBuffer = makeImpulse (1.0);

        processAll (longDecay, longBuffer);
        processAll (shortDecay, shortBuffer);

        const auto start = (int) (sampleRate * 0.5);
        const auto length = (int) (sampleRate * 0.4);

        const auto longTail = rmsDb (longBuffer, 0, start, length);
        const auto shortTail = rmsDb (shortBuffer, 0, start, length);

        check (longTail > shortTail + 20.0, "a longer decay leaves a louder tail");
    }

    //==========================================================================
    // Pre-delay holds the wet signal back, so the first 100 ms stay silent.
    {
        MyFirstReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        prepare (processor);

        auto buffer = makeImpulse (1.0);
        processAll (processor, buffer);

        const auto before = (int) (sampleRate * 0.09);
        const auto after = (int) (sampleRate * 0.1);

        check (rmsDb (buffer, 0, 0, before) < -100.0,
               "pre-delay keeps the wet signal silent before 100 ms");
        check (rmsDb (buffer, 0, after, (int) (sampleRate * 0.3)) > -80.0,
               "the reverb starts after the pre-delay");
    }

    //==========================================================================
    // Width 0 % collapses the wet signal to mono; 100 % keeps the two sides
    // different, which is the point of a stereo reverb.
    {
        MyFirstReverbAudioProcessor mono;
        MyFirstReverbAudioProcessor wide;

        for (auto* processor : { &mono, &wide })
        {
            prepare (*processor);
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::predelay, 0.0f);
            setParameterValue (*processor, ParamIDs::decay, 2.0f);
        }

        setParameterValue (mono, ParamIDs::width, 0.0f);
        setParameterValue (wide, ParamIDs::width, 100.0f);

        auto monoBuffer = makeImpulse (0.5);
        auto wideBuffer = makeImpulse (0.5);

        processAll (mono, monoBuffer);
        processAll (wide, wideBuffer);

        bool monoMatches = true;
        bool wideDiffers = false;

        for (int i = 0; i < monoBuffer.getNumSamples(); ++i)
        {
            const auto left  = monoBuffer.getSample (0, i);
            const auto right = monoBuffer.getSample (1, i);

            if (std::abs (left - right) > 1.0e-6f)
                monoMatches = false;

            if (std::abs (wideBuffer.getSample (0, i) - wideBuffer.getSample (1, i)) > 1.0e-4f)
                wideDiffers = true;
        }

        check (monoMatches, "width 0 % makes the wet signal mono");
        check (wideDiffers, "width 100 % decorrelates the two sides");
    }

    //==========================================================================
    // The longest decay and the largest room must not run away with a hot
    // continuous input.
    {
        MyFirstReverbAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 20.0f);
        setParameterValue (processor, ParamIDs::size, 150.0f);
        setParameterValue (processor, ParamIDs::damping, 200.0f);

        auto buffer = makeSine (220.0, 3.0, 1.0f);
        processAll (processor, buffer);

        check (std::isfinite (peak (buffer)) && peak (buffer) < 50.0f,
               "maximum decay and size stay stable with a full-scale input");
    }

    //==========================================================================
    // The wet-level meter holds the peak until it is read, then resets.
    {
        MyFirstReverbAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);

        check (processor.getWetLevelDb() > -60.0f, "the meter reports the wet level");
        check (std::abs (processor.getWetLevelDb() + 120.0f) < 1.0e-6f,
               "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstReverbAudioProcessor processor;

        for (const auto* id : { ParamIDs::predelay })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto value : { 10.0f, 99.96f, 150.0f, 199.94f, 199.99f, 200.0f })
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
        MyFirstReverbAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::decay, 7.5f);
        setParameterValue (processor, ParamIDs::size, 125.0f);
        setParameterValue (processor, ParamIDs::predelay, 80.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstReverbAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* decay = restored.getValueTreeState().getParameter (ParamIDs::decay);
        auto* size = restored.getValueTreeState().getParameter (ParamIDs::size);

        check (std::abs (decay->convertFrom0to1 (decay->getValue()) - 7.5f) < 0.01f,
               "the decay survives a state round-trip");
        check (std::abs (size->convertFrom0to1 (size->getValue()) - 125.0f) < 0.01f,
               "the size survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstReverbAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstReverbAudioProcessorEditor> editor (
            static_cast<MyFirstReverbAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 440);

            auto* predelaySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("predelaySlider"));
            auto* decaySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("decaySlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (predelaySlider != nullptr && decaySlider != nullptr && mixSlider != nullptr,
                   "the pre-delay, decay and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 440,
                   "700x440 is the smallest size the layout allows");

            if (predelaySlider != nullptr && decaySlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::predelay, 45.0f);
                setParameterValue (editorProcessor, ParamIDs::decay, 3.5f);

                check (std::abs (predelaySlider->getValue() - 45.0) < 0.01,
                       "the pre-delay parameter reaches its knob");
                check (std::abs (decaySlider->getValue() - 3.5) < 0.01,
                       "the decay parameter reaches its knob");

                check (! predelaySlider->getBounds().intersects (decaySlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
