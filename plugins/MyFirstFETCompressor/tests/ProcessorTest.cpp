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

    void setParameterValue (MyFirstFETCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstFETCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFETCompressorAudioProcessor& processor,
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
                                       float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeLinkedSine (double frequency, double seconds)
    {
        auto buffer = makeSine (frequency, seconds, 0.5f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);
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

    void setRatio (MyFirstFETCompressorAudioProcessor& processor, int index)
    {
        setParameterValue (processor, ParamIDs::ratio, (float) index);
    }

    void setDefaults (MyFirstFETCompressorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::input, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        setParameterValue (processor, ParamIDs::sidechain, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }
}

int main()
{
    //==========================================================================
    // A 4:1 ratio at 12 dB over the fixed threshold has to take about 9 dB off
    // the signal, and the meter has to report the same reduction.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 0);

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto drop = levelDropDb (reference, buffer);

        check (drop > 7.5 && drop < 10.5,
               (juce::String ("4:1 takes about 9 dB off a 12 dB over-threshold tone (")
                + juce::String (drop, 2) + " dB)").toRawUTF8());

        const auto meter = processor.readGainReductionDb();

        check (meter > 7.5 && meter < 10.5,
               (juce::String ("the gain reduction meter reports the same 9 dB (")
                + juce::String (meter, 2) + " dB)").toRawUTF8());
        check (processor.readGainReductionDb() < 0.001f,
               "reading the gain reduction meter clears it");
    }

    //==========================================================================
    // A harder ratio has to compress more than 4:1 on the same signal.
    {
        const auto dropForRatio = [] (int ratioIndex)
        {
            MyFirstFETCompressorAudioProcessor processor;
            setDefaults (processor);
            setRatio (processor, ratioIndex);

            prepare (processor);

            auto buffer = makeSine (1000.0, 1.5);
            const auto reference = buffer;

            processAll (processor, buffer);

            return levelDropDb (reference, buffer);
        };

        const auto gentle = dropForRatio (0);
        const auto hard = dropForRatio (3);

        check (hard > 10.5,
               (juce::String ("20:1 takes about 11.4 dB off the same tone (")
                + juce::String (hard, 2) + " dB)").toRawUTF8());
        check (hard > gentle + 1.5,
               "20:1 compresses more than 4:1");
    }

    //==========================================================================
    // Input drive pushes the signal further past the fixed threshold.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 0);
        setParameterValue (processor, ParamIDs::input, 12.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 1.5);
        processAll (processor, buffer);

        const auto meter = processor.readGainReductionDb();

        check (meter > 16.5 && meter < 19.5,
               (juce::String ("12 dB of input drive adds about 9 dB more reduction (")
                + juce::String (meter, 2) + " dB total)").toRawUTF8());
    }

    //==========================================================================
    // The sidechain high-pass keeps bass out of the detector.
    {
        const auto reductionForSidechain = [] (float sidechainHz)
        {
            MyFirstFETCompressorAudioProcessor processor;
            setDefaults (processor);
            setRatio (processor, 3);
            setParameterValue (processor, ParamIDs::sidechain, sidechainHz);

            prepare (processor);

            auto buffer = makeSine (50.0, 2.0);
            processAll (processor, buffer);

            return processor.readGainReductionDb();
        };

        const auto flat = reductionForSidechain (20.0f);
        const auto filtered = reductionForSidechain (500.0f);

        check (flat > 8.0,
               (juce::String ("a 50 Hz tone is compressed with the sidechain flat (")
                + juce::String (flat, 2) + " dB)").toRawUTF8());
        check (filtered < 1.0,
               (juce::String ("the 500 Hz sidechain high-pass removes the bass from the detector (")
                + juce::String (filtered, 2) + " dB)").toRawUTF8());
        check (flat - filtered > 6.0,
               "the sidechain high-pass changes how much the bass is compressed");
    }

    //==========================================================================
    // Mix 0 % has to be a bit-transparent passthrough.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 3);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "mix 0 % leaves the input untouched");
    }

    //==========================================================================
    // The parameter bypass and the host bypass both settle on the dry signal.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 3);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the input through");
    }

    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 3);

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
    // Stereo link: a loud left channel has to pull the quiet right one down.
    {
        const auto rightDrop = [] (bool link)
        {
            MyFirstFETCompressorAudioProcessor processor;
            setDefaults (processor);
            setRatio (processor, 3);

            prepare (processor);

            auto buffer = makeLinkedSine (1000.0, 1.5);

            if (! link)
                buffer.clear (0, 0, buffer.getNumSamples());

            const auto reference = buffer;
            processAll (processor, buffer);

            return levelDropDb (reference, buffer, 1);
        };

        const auto linked = rightDrop (true);
        const auto unlinked = rightDrop (false);

        check (linked > 8.0,
               (juce::String ("a loud left channel pulls the right one down (")
                + juce::String (linked, 2) + " dB)").toRawUTF8());
        check (std::abs (unlinked) < 0.5,
               "the quiet channel is left alone when the loud one is silent");
    }

    //==========================================================================
    // Output gain is applied after compression.
    {
        const auto levelForOutput = [] (float outputDb)
        {
            MyFirstFETCompressorAudioProcessor processor;
            setDefaults (processor);
            setRatio (processor, 3);
            setParameterValue (processor, ParamIDs::output, outputDb);

            prepare (processor);

            auto buffer = makeSine (1000.0, 1.5);
            processAll (processor, buffer);

            return rmsDb (buffer, 0, steadyStart (buffer), steadyLength (buffer));
        };

        const auto unity = levelForOutput (0.0f);
        const auto trimmed = levelForOutput (-6.0f);

        check (std::abs ((unity - trimmed) - 6.0) < 0.5,
               "the output trim moves the compressed signal by 6 dB");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::input, 7.5f);
        setParameterValue (processor, ParamIDs::output, -3.0f);
        setParameterValue (processor, ParamIDs::attack, 3.5f);
        setParameterValue (processor, ParamIDs::release, 400.0f);
        setParameterValue (processor, ParamIDs::sidechain, 120.0f);
        setParameterValue (processor, ParamIDs::mix, 45.0f);
        setRatio (processor, 2);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstFETCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        auto* input = apvts.getParameter (ParamIDs::input);
        auto* output = apvts.getParameter (ParamIDs::output);
        auto* attack = apvts.getParameter (ParamIDs::attack);
        auto* release = apvts.getParameter (ParamIDs::release);
        auto* sidechain = apvts.getParameter (ParamIDs::sidechain);
        auto* mix = apvts.getParameter (ParamIDs::mix);
        auto* ratio = apvts.getParameter (ParamIDs::ratio);

        check (std::abs (input->convertFrom0to1 (input->getValue()) - 7.5f) < 0.1f,
               "the input drive survives a state round-trip");
        check (std::abs (output->convertFrom0to1 (output->getValue()) + 3.0f) < 0.1f,
               "the output trim survives a state round-trip");
        check (std::abs (attack->convertFrom0to1 (attack->getValue()) - 3.5f) < 0.05f,
               "the attack survives a state round-trip");
        check (std::abs (release->convertFrom0to1 (release->getValue()) - 400.0f) < 1.0f,
               "the release survives a state round-trip");
        check (std::abs (sidechain->convertFrom0to1 (sidechain->getValue()) - 120.0f) < 0.5f,
               "the sidechain high-pass survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 45.0f) < 0.1f,
               "the mix survives a state round-trip");
        check (std::abs (ratio->convertFrom0to1 (ratio->getValue()) - 2.0f) < 0.01f,
               "the ratio survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstFETCompressorAudioProcessor processor;

        for (const auto* id : { ParamIDs::input, ParamIDs::ratio, ParamIDs::attack,
                                ParamIDs::release, ParamIDs::sidechain, ParamIDs::mix,
                                ParamIDs::output })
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
    // Mono layout: the detector has to work without a second channel.
    {
        MyFirstFETCompressorAudioProcessor processor;
        setDefaults (processor);
        setRatio (processor, 0);

        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 1.5));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.5f);

        const auto reference = buffer;
        processAll (processor, buffer);

        check (levelDropDb (reference, buffer) > 7.5,
               "a mono buffer is compressed through the single detector path");
    }

    //==========================================================================
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide at the smallest allowed size.
    {
        MyFirstFETCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstFETCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstFETCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (680, 340);

            auto* inputSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("inputSlider"));
            auto* attackSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("attackSlider"));
            auto* releaseSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("releaseSlider"));
            auto* sidechainSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sidechainSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* outputSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));
            auto* ratioBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("ratioBox"));

            check (inputSlider != nullptr && attackSlider != nullptr
                       && releaseSlider != nullptr && sidechainSlider != nullptr
                       && mixSlider != nullptr && outputSlider != nullptr
                       && ratioBox != nullptr,
                   "all six knobs and the ratio menu are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 680
                       && constrainer->getMinimumHeight() == 340,
                   "680x340 is the smallest size the layout allows");

            if (inputSlider != nullptr && ratioBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::input, 12.0f);
                setParameterValue (editorProcessor, ParamIDs::ratio, 3.0f);

                check (std::abs (inputSlider->getValue() - 12.0) < 0.1,
                       "the input knob follows its parameter");
                check (ratioBox->getSelectedItemIndex() == 3,
                       "the ratio menu follows its parameter");
            }
        }
    }

    return report();
}
