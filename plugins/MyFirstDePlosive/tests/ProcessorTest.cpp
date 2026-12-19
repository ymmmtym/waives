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

    void setParameterValue (MyFirstDePlosiveAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDePlosiveAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDePlosiveAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // A low-frequency burst surrounded by silence, the shape of a plosive.
    juce::AudioBuffer<float> makeBurst (double frequency, double seconds,
                                        float amplitude = 0.5f, int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        buffer.clear();

        const auto first = (int) (sampleRate * 0.1);
        const auto last  = (int) (sampleRate * 0.3);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = first; i < last; ++i)
                samples[i] = amplitude * (float) std::sin (increment * (double) (i - first));
        }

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

    double reductionDb (const juce::AudioBuffer<float>& reference,
                        const juce::AudioBuffer<float>& processed,
                        int start, int length)
    {
        return rmsDb (reference, 0, start, length) - rmsDb (processed, 0, start, length);
    }

    bool buffersMatchFrom (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int startSample,
                           float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = startSample; i < a.getNumSamples(); ++i)
            {
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;

                if (std::abs (left[i] - right[i]) > tolerance)
                    return false;
            }
        }

        return true;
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
    // Amount 0 has to be a bit-transparent passthrough: the low and high bands
    // sum back to the input.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        auto buffer = makeBurst (60.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "amount 0 is a transparent passthrough");
    }

    //==========================================================================
    // A 60 Hz burst is the target, and it has to come down clearly.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 120.0f);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        prepare (processor);

        auto buffer = makeBurst (60.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.15);
        const auto length = (int) (sampleRate * 0.10);
        const auto reduction = reductionDb (reference, buffer, start, length);

        check (reduction > 6.0,
               "a 60 Hz plosive burst is reduced by more than 6 dB");
        check (allFinite (buffer), "the processed burst stays finite");
    }

    //==========================================================================
    // Speech above the plosive band must not be touched.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 120.0f);
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.2);
        const auto length = (int) (sampleRate * 0.2);
        const auto delta = rmsDb (buffer, 0, start, length)
                           - rmsDb (reference, 0, start, length);

        check (std::abs (delta) < 0.2,
               "a 1 kHz tone keeps its level");
    }

    //==========================================================================
    // Amount scales the reduction.
    {
        const auto reduction = [] (float amount)
        {
            MyFirstDePlosiveAudioProcessor processor;
            setParameterValue (processor, ParamIDs::frequency, 120.0f);
            setParameterValue (processor, ParamIDs::threshold, -30.0f);
            setParameterValue (processor, ParamIDs::amount, amount);
            setParameterValue (processor, ParamIDs::release, 100.0f);
            prepare (processor);

            auto buffer = makeBurst (60.0, 0.5);
            const auto reference = buffer;

            processAll (processor, buffer);

            return reductionDb (reference, buffer,
                                (int) (sampleRate * 0.15), (int) (sampleRate * 0.10));
        };

        const auto none = reduction (0.0f);
        const auto half = reduction (50.0f);
        const auto full = reduction (100.0f);

        check (std::abs (none) < 0.1, "amount 0 leaves the plosive alone");
        check (half > 2.0, "amount 50 reduces the plosive");
        check (full > half + 2.0, "amount 100 reduces it further");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeBurst (60.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the signal through");

        auto hostBuffer = makeBurst (60.0, 0.5);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatchFrom (hostBuffer, hostReference, (int) (sampleRate * 0.05)),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // Mono input is processed too.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor, 1);

        auto buffer = makeBurst (60.0, 0.5, 0.5f, 1);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = reductionDb (reference, buffer,
                                            (int) (sampleRate * 0.15), (int) (sampleRate * 0.10));

        check (reduction > 6.0, "a mono plosive burst is reduced");
    }

    //==========================================================================
    // Silence stays silent and extreme settings stay finite.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::release, 20.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();

        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");

        auto hot = makeBurst (60.0, 0.5, 0.99f);
        processAll (processor, hot);
        check (allFinite (hot), "extreme settings stay finite");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDePlosiveAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 200.0f);
        setParameterValue (processor, ParamIDs::threshold, -45.0f);
        setParameterValue (processor, ParamIDs::amount, 60.0f);
        setParameterValue (processor, ParamIDs::release, 300.0f);
        setParameterValue (processor, ParamIDs::mix, 80.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDePlosiveAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto value = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (value (ParamIDs::frequency) - 200.0f) < 0.5f,
               "the frequency survives a state round-trip");
        check (std::abs (value (ParamIDs::threshold) + 45.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (value (ParamIDs::amount) - 60.0f) < 0.1f,
               "the amount survives a state round-trip");
        check (std::abs (value (ParamIDs::release) - 300.0f) < 0.5f,
               "the release survives a state round-trip");
        check (std::abs (value (ParamIDs::mix) - 80.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDePlosiveAudioProcessor processor;

        for (const auto* id : { ParamIDs::frequency, ParamIDs::threshold,
                                ParamIDs::amount, ParamIDs::release,
                                ParamIDs::mix, ParamIDs::bypass })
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
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide at the smallest allowed size.
    {
        MyFirstDePlosiveAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDePlosiveAudioProcessorEditor> editor (
            static_cast<MyFirstDePlosiveAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 300);

            auto* frequencySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("frequencySlider"));
            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* amountSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("amountSlider"));
            auto* releaseSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("releaseSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (frequencySlider != nullptr && thresholdSlider != nullptr
                       && amountSlider != nullptr && releaseSlider != nullptr
                       && mixSlider != nullptr,
                   "all five knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 300,
                   "560x300 is the smallest size the layout allows");

            if (frequencySlider != nullptr && amountSlider != nullptr
                && thresholdSlider != nullptr && releaseSlider != nullptr
                && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::frequency, 180.0f);
                setParameterValue (editorProcessor, ParamIDs::amount, 40.0f);
                setParameterValue (editorProcessor, ParamIDs::mix, 70.0f);

                check (std::abs (frequencySlider->getValue() - 180.0) < 0.5,
                       "the frequency parameter reaches its knob");
                check (std::abs (amountSlider->getValue() - 40.0) < 0.1,
                       "the amount parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 70.0) < 0.1,
                       "the mix parameter reaches its knob");

                check (! frequencySlider->getBounds().intersects (thresholdSlider->getBounds())
                           && ! amountSlider->getBounds().intersects (releaseSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return report();
}
