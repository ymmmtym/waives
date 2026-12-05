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

    void setParameterValue (MyFirstAutoFilterAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoFilterAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoFilterAudioProcessor& processor,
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

    double windowRmsDb (const juce::AudioBuffer<float>& buffer, double startSeconds, double lengthSeconds)
    {
        const auto start = (int) (startSeconds * sampleRate);
        const auto length = juce::jmin ((int) (lengthSeconds * sampleRate),
                                        buffer.getNumSamples() - start);
        return rmsDb (buffer, 0, start, length);
    }

    double tailRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rmsDb (buffer, channel, start, buffer.getNumSamples() - start);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % is the dry signal, exactly, even while the filter is running.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 200.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 200.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 200.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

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
    // A session saved with the bypass on starts bypassed on the first block,
    // even with a large output gain waiting on the other side.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.02);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a bypassed session starts bypassed on the first block");
    }

    //==========================================================================
    // Low pass: a 5 kHz tone 4.6 octaves above a 200 Hz cutoff must disappear.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 200.0f);
        setParameterValue (processor, ParamIDs::resonance, 30.0f);
        setParameterValue (processor, ParamIDs::envAmount, 0.0f);
        setParameterValue (processor, ParamIDs::lfoDepth, 0.0f);
        setParameterValue (processor, ParamIDs::filterType, 0.0f);
        prepare (processor);

        auto buffer = makeSine (5000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = tailRmsDb (reference, 0) - tailRmsDb (buffer, 0);

        check (reduction > 20.0, "low pass removes a tone well above the cutoff");
    }

    //==========================================================================
    // High pass: the same 5 kHz tone passes through a 200 Hz high pass.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 200.0f);
        setParameterValue (processor, ParamIDs::resonance, 30.0f);
        setParameterValue (processor, ParamIDs::envAmount, 0.0f);
        setParameterValue (processor, ParamIDs::lfoDepth, 0.0f);
        setParameterValue (processor, ParamIDs::filterType, 2.0f);
        prepare (processor);

        auto buffer = makeSine (5000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = tailRmsDb (buffer, 0) - tailRmsDb (reference, 0);

        check (std::abs (gain) < 0.5, "high pass keeps a tone well above the cutoff");
    }

    //==========================================================================
    // Resonance lifts the level around the cutoff.
    {
        MyFirstAutoFilterAudioProcessor flat;
        MyFirstAutoFilterAudioProcessor resonant;

        for (auto* processor : { &flat, &resonant })
        {
            setParameterValue (*processor, ParamIDs::cutoff, 1000.0f);
            setParameterValue (*processor, ParamIDs::envAmount, 0.0f);
            setParameterValue (*processor, ParamIDs::lfoDepth, 0.0f);
            setParameterValue (*processor, ParamIDs::filterType, 0.0f);
            prepare (*processor);
        }

        setParameterValue (flat, ParamIDs::resonance, 0.0f);
        setParameterValue (resonant, ParamIDs::resonance, 90.0f);

        auto flatBuffer = makeSine (1000.0, 1.0);
        auto resonantBuffer = flatBuffer;

        processAll (flat, flatBuffer);
        processAll (resonant, resonantBuffer);

        const auto boost = tailRmsDb (resonantBuffer, 0) - tailRmsDb (flatBuffer, 0);

        check (boost > 6.0, "resonance boosts the level at the cutoff");
    }

    //==========================================================================
    // Envelope follower: a loud input opens a low cutoff and lets a 2 kHz tone
    // through, where the same filter with no envelope amount blocks it.
    {
        MyFirstAutoFilterAudioProcessor staticFilter;
        MyFirstAutoFilterAudioProcessor envelopeFilter;

        for (auto* processor : { &staticFilter, &envelopeFilter })
        {
            setParameterValue (*processor, ParamIDs::cutoff, 300.0f);
            setParameterValue (*processor, ParamIDs::resonance, 20.0f);
            setParameterValue (*processor, ParamIDs::lfoDepth, 0.0f);
            setParameterValue (*processor, ParamIDs::filterType, 0.0f);
            prepare (*processor);
        }

        setParameterValue (staticFilter, ParamIDs::envAmount, 0.0f);
        setParameterValue (envelopeFilter, ParamIDs::envAmount, 100.0f);
        setParameterValue (envelopeFilter, ParamIDs::envAttack, 1.0f);
        setParameterValue (envelopeFilter, ParamIDs::envRelease, 100.0f);

        auto staticBuffer = makeSine (2000.0, 1.0, 0.8f);
        auto envelopeBuffer = staticBuffer;

        processAll (staticFilter, staticBuffer);
        processAll (envelopeFilter, envelopeBuffer);

        const auto opening = tailRmsDb (envelopeBuffer, 0) - tailRmsDb (staticBuffer, 0);

        check (opening > 12.0, "the envelope opens the filter on a loud input");
    }

    //==========================================================================
    // LFO: at 2 Hz the cutoff is closed at the start of the cycle and open a
    // quarter cycle later, so the same tone gets louder.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 300.0f);
        setParameterValue (processor, ParamIDs::resonance, 20.0f);
        setParameterValue (processor, ParamIDs::envAmount, 0.0f);
        setParameterValue (processor, ParamIDs::lfoRate, 2.0f);
        setParameterValue (processor, ParamIDs::lfoDepth, 100.0f);
        setParameterValue (processor, ParamIDs::filterType, 0.0f);
        prepare (processor);

        auto buffer = makeSine (2000.0, 0.5, 0.8f);
        processAll (processor, buffer);

        const auto closed = windowRmsDb (buffer, 0.005, 0.025);
        const auto open   = windowRmsDb (buffer, 0.115, 0.025);

        check (open - closed > 10.0, "the LFO swings the cutoff over the cycle");
    }

    //==========================================================================
    // Output gain is applied after the filter, so 6 dB must double the level.
    {
        MyFirstAutoFilterAudioProcessor unity;
        MyFirstAutoFilterAudioProcessor boosted;

        for (auto* processor : { &unity, &boosted })
        {
            setParameterValue (*processor, ParamIDs::cutoff, 20000.0f);
            setParameterValue (*processor, ParamIDs::resonance, 0.0f);
            setParameterValue (*processor, ParamIDs::envAmount, 0.0f);
            setParameterValue (*processor, ParamIDs::lfoDepth, 0.0f);
            prepare (*processor);
        }

        setParameterValue (unity, ParamIDs::output, 0.0f);
        setParameterValue (boosted, ParamIDs::output, 6.0f);

        auto unityBuffer = makeSine (440.0, 0.5);
        auto boostedBuffer = unityBuffer;

        processAll (unity, unityBuffer);
        processAll (boosted, boostedBuffer);

        const auto gainDb = tailRmsDb (boostedBuffer, 0) - tailRmsDb (unityBuffer, 0);

        check (std::abs (gainDb - 6.0) < 0.2, "6 dB of output gain doubles the level");
    }

    //==========================================================================
    // The envelope meter holds the peak until it is read, then resets.
    {
        MyFirstAutoFilterAudioProcessor processor;
        setParameterValue (processor, ParamIDs::cutoff, 1000.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.2, 0.8f);
        processAll (processor, buffer);

        check (processor.getEnvelopeLevel() > 0.5f, "the meter reports the envelope level");
        check (std::abs (processor.getEnvelopeLevel()) < 1.0e-6f, "reading the meter clears it");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstAutoFilterAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::cutoff,     { 20.0f, 999.94f, 999.96f, 1000.0f, 19999.9f, 20000.0f } },
            { ParamIDs::envAttack,  { 0.1f, 99.96f, 100.0f, 199.99f, 200.0f } },
            { ParamIDs::envRelease, { 5.0f, 999.94f, 999.96f, 2000.0f } },
            { ParamIDs::lfoRate,    { 0.05f, 0.1f, 1.0f, 19.99f, 20.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);

                const auto message = juce::String (testCase.id) + " text settles: "
                                     + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstAutoFilterAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::cutoff, 1234.5f);
        setParameterValue (processor, ParamIDs::envAmount, -55.0f);
        setParameterValue (processor, ParamIDs::filterType, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstAutoFilterAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* cutoff = restored.getValueTreeState().getParameter (ParamIDs::cutoff);
        auto* envAmount = restored.getValueTreeState().getParameter (ParamIDs::envAmount);
        auto* filterType = restored.getValueTreeState().getParameter (ParamIDs::filterType);

        check (std::abs (cutoff->convertFrom0to1 (cutoff->getValue()) - 1234.5f) < 0.1f,
               "the cutoff survives a state round-trip");
        check (std::abs (envAmount->convertFrom0to1 (envAmount->getValue()) + 55.0f) < 0.1f,
               "the envelope amount survives a state round-trip");
        check (std::abs (filterType->convertFrom0to1 (filterType->getValue()) - 2.0f) < 0.01f,
               "the filter type survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the knobs exist, point at their parameters and do not
    // collide with each other at the smallest allowed size.
    {
        MyFirstAutoFilterAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstAutoFilterAudioProcessorEditor> editor (
            static_cast<MyFirstAutoFilterAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (700, 460);

            auto* cutoffSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("cutoffSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* typeBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("filterTypeBox"));

            check (cutoffSlider != nullptr && mixSlider != nullptr && typeBox != nullptr,
                   "the cutoff, mix and type controls are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 700
                       && constrainer->getMinimumHeight() == 460,
                   "700x460 is the smallest size the layout allows");

            if (cutoffSlider != nullptr && mixSlider != nullptr && typeBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::cutoff, 4321.0f);
                setParameterValue (editorProcessor, ParamIDs::mix, 42.0f);
                setParameterValue (editorProcessor, ParamIDs::filterType, 1.0f);

                check (std::abs (cutoffSlider->getValue() - 4321.0) < 0.5,
                       "the cutoff parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 42.0) < 0.01,
                       "the mix parameter reaches its knob");
                check (typeBox->getSelectedItemIndex() == 1,
                       "the filter type parameter reaches its combo box");

                check (! cutoffSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
