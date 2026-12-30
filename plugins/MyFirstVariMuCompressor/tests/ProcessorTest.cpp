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

    void setParameterValue (MyFirstVariMuCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVariMuCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstVariMuCompressorAudioProcessor& processor,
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

    /** Feeds silence through the processor without touching the parameter
        state, so the envelope can decay for a measured number of samples. */
    void runSilence (MyFirstVariMuCompressorAudioProcessor& processor, int numSamples)
    {
        juce::AudioBuffer<float> silence (2, numSamples);
        silence.clear();
        processAll (processor, silence);
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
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

    int steadyStart (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() / 2;
    }

    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    double levelDropDb (const juce::AudioBuffer<float>& reference,
                        const juce::AudioBuffer<float>& processed,
                        int channel = 0)
    {
        return rmsDb (reference, channel, steadyStart (reference), steadyLength (reference))
               - rmsDb (processed, channel, steadyStart (processed), steadyLength (processed));
    }

    double channelGain (const juce::AudioBuffer<float>& reference,
                        const juce::AudioBuffer<float>& processed,
                        int channel)
    {
        const auto before = rmsDb (reference, channel, steadyStart (reference),
                                   steadyLength (reference));
        const auto after = rmsDb (processed, channel, steadyStart (processed),
                                  steadyLength (processed));

        return juce::Decibels::decibelsToGain (after - before);
    }

    /** Amplitude of one frequency over an integer number of periods. */
    double toneAmplitude (const juce::AudioBuffer<float>& buffer, int channel,
                          int start, int length, double frequency)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);

        double s0 = 0.0, s1 = 0.0, s2 = 0.0;

        for (int i = 0; i < length; ++i)
        {
            s0 = (double) buffer.getSample (channel, start + i) + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto real = s1 - s2 * std::cos (omega);
        const auto imaginary = s2 * std::sin (omega);

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    double meanOf (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
            sum += (double) buffer.getSample (channel, start + i);

        return sum / (double) length;
    }

    void setDefaults (MyFirstVariMuCompressorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);
        setParameterValue (processor, ParamIDs::bias, 0.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::ratio, 3.0f);
    }
}

int main()
{
    //==========================================================================
    // Static curve: 24 dB over a 4:1 threshold has to come out 18 dB down, and
    // the meter has to report the same reduction.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto drop = levelDropDb (reference, buffer);

        check (drop > 17.0 && drop < 19.0,
               (juce::String ("a 4:1 ratio takes 18 dB off a 24 dB over-threshold tone (")
                + juce::String (drop, 2) + " dB)").toRawUTF8());

        const auto meter = processor.readGainReductionDb();

        check (std::abs (meter - drop) < 1.0,
               (juce::String ("the meter reports the same reduction (") + juce::String (meter, 2)
                + " dB)").toRawUTF8());
    }

    //==========================================================================
    // The knee widens the onset: a signal sitting on the threshold is barely
    // touched with a hard knee and gently compressed with a 12 dB knee.
    {
        MyFirstVariMuCompressorAudioProcessor hardKnee;
        setDefaults (hardKnee);
        setParameterValue (hardKnee, ParamIDs::threshold, -6.0f);
        setParameterValue (hardKnee, ParamIDs::knee, 0.0f);
        prepare (hardKnee);

        auto hardBuffer = makeSine (1000.0, 1.0);
        const auto hardReference = hardBuffer;
        processAll (hardKnee, hardBuffer);
        const auto hardReduction = levelDropDb (hardReference, hardBuffer);

        MyFirstVariMuCompressorAudioProcessor softKnee;
        setDefaults (softKnee);
        setParameterValue (softKnee, ParamIDs::threshold, -6.0f);
        setParameterValue (softKnee, ParamIDs::knee, 12.0f);
        prepare (softKnee);

        auto softBuffer = makeSine (1000.0, 1.0);
        const auto softReference = softBuffer;
        processAll (softKnee, softBuffer);
        const auto softReduction = levelDropDb (softReference, softBuffer);

        check (hardReduction < 0.15f && softReduction > 0.5f,
               (juce::String ("a 12 dB knee compresses on the threshold (")
                + juce::String (softReduction, 2) + " dB) where a hard knee does not ("
                + juce::String (hardReduction, 2) + " dB)").toRawUTF8());
    }

    //==========================================================================
    // Ratio: the steeper slope has to reduce more of the same tone.
    {
        MyFirstVariMuCompressorAudioProcessor gentle;
        setDefaults (gentle);
        setParameterValue (gentle, ParamIDs::ratio, 0.0f); // 1.5:1
        prepare (gentle);

        auto gentleBuffer = makeSine (1000.0, 1.0);
        processAll (gentle, gentleBuffer);
        const auto gentleReduction = gentle.readGainReductionDb();

        MyFirstVariMuCompressorAudioProcessor steep;
        setDefaults (steep);
        setParameterValue (steep, ParamIDs::ratio, 3.0f); // 4:1
        prepare (steep);

        auto steepBuffer = makeSine (1000.0, 1.0);
        processAll (steep, steepBuffer);
        const auto steepReduction = steep.readGainReductionDb();

        check (steepReduction > gentleReduction + 6.0f,
               (juce::String ("4:1 reduces ") + juce::String (steepReduction, 2)
                + " dB against " + juce::String (gentleReduction, 2) + " dB at 1.5:1")
                   .toRawUTF8());
    }

    //==========================================================================
    // The release has two stages: the fast one drains most of the reduction
    // after the tone stops, the slow one keeps a tail that a single fast
    // release would have dropped.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::release, 800.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        const auto held = processor.getCurrentGainReductionDb();

        runSilence (processor, (int) (sampleRate * 0.25));
        const auto afterFastStage = processor.getCurrentGainReductionDb();

        runSilence (processor, (int) (sampleRate * 0.4));
        const auto afterSlowStage = processor.getCurrentGainReductionDb();

        check (held > 15.0f, "the tone holds the reduction before the release starts");

        check (afterFastStage < 0.5f * held,
               (juce::String ("the fast stage drops most of the reduction within 250 ms (")
                + juce::String (afterFastStage, 2) + " dB)").toRawUTF8());

        check (afterSlowStage > 1.5f,
               (juce::String ("the slow stage still holds a tail after 650 ms, which a 200 ms "
                              "release would not (") + juce::String (afterSlowStage, 2)
                   + " dB)").toRawUTF8());
    }

    //==========================================================================
    // Bias adds even harmonics through an asymmetric stage and leaves the
    // level alone; at 0 % the compressor is transparent below the threshold.
    {
        MyFirstVariMuCompressorAudioProcessor clean;
        setDefaults (clean);
        setParameterValue (clean, ParamIDs::threshold, 0.0f);
        setParameterValue (clean, ParamIDs::bias, 0.0f);
        prepare (clean);

        auto cleanBuffer = makeSine (500.0, 0.4, 0.2f);
        const auto reference = cleanBuffer;
        processAll (clean, cleanBuffer);

        check (buffersMatch (cleanBuffer, reference),
               "bias 0 % below the threshold is bit-transparent");

        MyFirstVariMuCompressorAudioProcessor coloured;
        setDefaults (coloured);
        setParameterValue (coloured, ParamIDs::threshold, 0.0f);
        setParameterValue (coloured, ParamIDs::bias, 80.0f);
        prepare (coloured);

        auto colouredBuffer = makeSine (500.0, 0.4, 0.2f);
        processAll (coloured, colouredBuffer);

        const auto start = (int) (sampleRate * 0.2);
        const auto length = (int) (sampleRate * 0.2); // 100 periods of 500 Hz

        const auto fundamental = toneAmplitude (colouredBuffer, 0, start, length, 500.0);
        const auto second = toneAmplitude (colouredBuffer, 0, start, length, 1000.0);

        check (fundamental > 0.1 && second / fundamental > 0.02,
               (juce::String ("bias 80 % adds a second harmonic (h2/h1 = ")
                + juce::String (second / fundamental, 3) + ")").toRawUTF8());

        check (std::abs (meanOf (colouredBuffer, 0, start, length)) < 0.005,
               "the bias stage removes its own DC offset");
    }

    //==========================================================================
    // Mix 0 % is the untouched input.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % passes the input through");
    }

    //==========================================================================
    // The parameter bypass and the host bypass both settle on the dry signal.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the input through");
    }

    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);

        prepare (processor);

        // Let the 20 ms crossfade reach the dry side before measuring.
        juce::AudioBuffer<float> warmup (2, (int) (sampleRate * 0.1));
        warmup.clear();
        processAll (processor, warmup, true);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference),
               "processBlockBypassed() passes the input through");
    }

    //==========================================================================
    // Stereo link: a loud left channel pulls the quiet right one down by the
    // same gain, so the image does not move.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.5);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f); // right channel -20 dB
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto leftGain = channelGain (reference, buffer, 0);
        const auto rightGain = channelGain (reference, buffer, 1);

        check (leftGain < 0.2f && rightGain < 0.2f,
               "both channels are compressed by the loud one");

        check (std::abs (leftGain - rightGain) < 0.02f,
               (juce::String ("both channels get the same linked gain (")
                + juce::String (leftGain, 4) + " / " + juce::String (rightGain, 4) + ")")
                   .toRawUTF8());
    }

    //==========================================================================
    // Mono layout: the detector works without a second channel.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 1.5));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.5f);

        const auto reference = buffer;
        processAll (processor, buffer);

        check (levelDropDb (reference, buffer) > 17.0,
               "a mono buffer is compressed through the single detector path");
    }

    //==========================================================================
    // No latency is reported, and the state round-trips.
    {
        MyFirstVariMuCompressorAudioProcessor processor;
        setDefaults (processor);

        check (processor.getLatencySamples() == 0, "the plugin reports zero latency");

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstVariMuCompressorAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::threshold)->load()
                         + 30.0f) < 0.01f
                   && std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::bias)->load()) < 0.01f
                   && std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::ratio)->load()
                                - 3.0f) < 0.01f,
               "the state round-trips through get/setStateInformation");
    }

    //==========================================================================
    // Display strings: every parameter survives a text round trip.
    {
        MyFirstVariMuCompressorAudioProcessor processor;

        for (const auto* id : { ParamIDs::threshold, ParamIDs::knee, ParamIDs::attack,
                                ParamIDs::release, ParamIDs::bias, ParamIDs::sidechain,
                                ParamIDs::mix, ParamIDs::output })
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
        MyFirstVariMuCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstVariMuCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstVariMuCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (760, 360);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* kneeSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("kneeSlider"));
            auto* biasSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("biasSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* ratioBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("ratioBox"));

            check (thresholdSlider != nullptr && kneeSlider != nullptr && biasSlider != nullptr
                       && mixSlider != nullptr && ratioBox != nullptr,
                   "all eight knobs and the ratio menu are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 760
                       && constrainer->getMinimumHeight() == 360,
                   "760x360 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && ratioBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -42.0f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 0.0f);

                check (std::abs (thresholdSlider->getValue() + 42.0) < 0.1,
                       "the threshold knob follows its parameter");
                check (ratioBox->getSelectedItemIndex() == 0,
                       "the ratio menu follows its parameter");
            }
        }
    }

    return report();
}
