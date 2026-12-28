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

    void setParameterValue (MyFirstParallelCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstParallelCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstParallelCompressorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float peakGain)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (peakGain);
        return buffer;
    }

    // Settings that make the compressed path easy to predict: no knee, no
    // crush, a high pass far below the test tone and unity wet gain.
    void useFlatCompressor (MyFirstParallelCompressorAudioProcessor& processor,
                            float thresholdDb,
                            float ratio)
    {
        setParameterValue (processor, ParamIDs::threshold, thresholdDb);
        setParameterValue (processor, ParamIDs::ratio, ratio);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 150.0f);
        setParameterValue (processor, ParamIDs::highPass, 20.0f);
        setParameterValue (processor, ParamIDs::crush, 0.0f);
        setParameterValue (processor, ParamIDs::wetGain, 0.0f);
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

    float peakOf (const juce::AudioBuffer<float>& buffer, int channel)
    {
        return buffer.getMagnitude (channel, 0, buffer.getNumSamples());
    }

    // The second half of the buffer: past the attack and the high pass
    // settling, so the level reading is the steady state.
    int steadyStart (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }
    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    double steadyRmsDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        return rmsDb (buffer, channel, steadyStart (buffer), steadyLength (buffer));
    }
}

int main()
{
    //==========================================================================
    // Mix at 0 % leaves the input bit-for-bit alone: the crush path still runs,
    // but none of it reaches the output.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -40.0f, 20.0f);
        setParameterValue (processor, ParamIDs::crush, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "mix 0 % passes the input through untouched even with a hot crush path");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.9f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the input through untouched");
    }

    //==========================================================================
    // The bypass parameter is a crossfade back to the dry signal.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -40.0f, 20.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.9f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter returns the untouched input");
    }

    //==========================================================================
    // A signal above the threshold comes out squashed by the static curve.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -30.0f, 10.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.4, 1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto reduction = steadyRmsDb (buffer, 0) - steadyRmsDb (reference, 0);

        // 30 dB over the threshold at 10:1 is 27 dB of gain reduction.
        check (reduction < -25.0 && reduction > -29.0,
               (juce::String ("the compressed path applies about 27 dB at 1:1 peak")
                    + juce::String (reduction, 2) + " dB").toRawUTF8());
    }

    //==========================================================================
    // Below the threshold nothing is squashed.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -20.0f, 10.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.4, 0.01f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto delta = steadyRmsDb (buffer, 0) - steadyRmsDb (reference, 0);

        check (std::abs (delta) < 0.2,
               (juce::String ("a -40 dBFS tone under a -20 dB threshold passes: ")
                    + juce::String (delta, 2) + " dB").toRawUTF8());
    }

    //==========================================================================
    // A higher ratio squashes the same signal harder.
    {
        const auto reductionFor = [] (float ratio)
        {
            MyFirstParallelCompressorAudioProcessor processor;
            useFlatCompressor (processor, -30.0f, ratio);
            setParameterValue (processor, ParamIDs::listen, 1.0f);

            prepare (processor);

            auto buffer = makeSine (1000.0, 0.4, 1.0f);
            const auto reference = buffer;

            processAll (processor, buffer);

            return steadyRmsDb (buffer, 0) - steadyRmsDb (reference, 0);
        };

        const auto gentle = reductionFor (2.0f);
        const auto hard = reductionFor (20.0f);

        check (gentle < -5.0 && gentle > -20.0, "2:1 squashes gently");
        check (hard > gentle - 30.0 && hard < gentle - 5.0,
               "20:1 squashes the same signal much harder than 2:1");
    }

    //==========================================================================
    // The soft knee compresses less than a hard knee near the threshold.
    {
        const auto reductionFor = [] (float kneeDb)
        {
            MyFirstParallelCompressorAudioProcessor processor;
            useFlatCompressor (processor, -2.0f, 10.0f);
            setParameterValue (processor, ParamIDs::knee, kneeDb);
            setParameterValue (processor, ParamIDs::listen, 1.0f);

            prepare (processor);

            // Peak about 1 dB below the threshold: only a soft knee acts here.
            auto buffer = makeSine (1000.0, 0.4, 0.7f);
            const auto reference = buffer;

            processAll (processor, buffer);

            return steadyRmsDb (buffer, 0) - steadyRmsDb (reference, 0);
        };

        const auto hard = reductionFor (0.0f);
        const auto soft = reductionFor (12.0f);

        check (std::abs (hard) < 0.2, "a hard knee leaves a signal under the threshold alone");
        check (soft < hard - 0.3,
               (juce::String ("a soft knee already reduces just under the threshold: ")
                    + juce::String (soft, 2) + " dB vs " + juce::String (hard, 2) + " dB")
                   .toRawUTF8());
    }

    //==========================================================================
    // Release decides how fast the gain comes back after a loud burst.
    {
        const auto recoveryDb = [] (float releaseMs)
        {
            MyFirstParallelCompressorAudioProcessor processor;
            useFlatCompressor (processor, -30.0f, 10.0f);
            setParameterValue (processor, ParamIDs::release, releaseMs);
            setParameterValue (processor, ParamIDs::listen, 1.0f);

            prepare (processor);

            auto buffer = makeSine (1000.0, 0.6, 0.9f);
            // Both channels: the detector is linked, so a quiet left channel
            // alone would still see the burst on the right.
            const auto burstEnd = (int) (sampleRate * 0.2);
            buffer.applyGain (burstEnd, buffer.getNumSamples() - burstEnd, 0.005f);

            const auto quietReference = buffer;

            processAll (processor, buffer);

            // 150 ms after the burst, past the wet high pass ringing: only the
            // release decides what is left of the gain reduction.
            const auto start = (int) (sampleRate * 0.35);
            const auto length = (int) (sampleRate * 0.05);

            return rmsDb (buffer, 0, start, length) - rmsDb (quietReference, 0, start, length);
        };

        const auto fast = recoveryDb (20.0f);
        const auto slow = recoveryDb (1000.0f);

        check (slow < fast - 5.0,
               (juce::String ("a 1 s release holds the gain down far longer than 20 ms: ")
                    + juce::String (slow, 2) + " dB vs " + juce::String (fast, 2) + " dB")
                   .toRawUTF8());
    }

    //==========================================================================
    // The wet high pass keeps the low end out of the squashed path.
    {
        const auto lowLevelFor = [] (float highPassHz)
        {
            MyFirstParallelCompressorAudioProcessor processor;
            useFlatCompressor (processor, 0.0f, 4.0f);
            setParameterValue (processor, ParamIDs::highPass, highPassHz);
            setParameterValue (processor, ParamIDs::mix, 100.0f);

            prepare (processor);

            auto buffer = makeSine (50.0, 0.5, 0.5f);
            const auto reference = buffer;

            processAll (processor, buffer);

            return steadyRmsDb (buffer, 0) - steadyRmsDb (reference, 0);
        };

        const auto flat = lowLevelFor (20.0f);
        const auto filtered = lowLevelFor (320.0f);

        check (std::abs (flat) < 0.3, "a 20 Hz corner leaves 50 Hz alone");
        check (filtered < -12.0, "a 320 Hz corner removes much of the 50 Hz from the blend");
    }

    //==========================================================================
    // Crush only shapes the compressed path, and it saturates hot material.
    {
        const auto peakFor = [] (float crushPercent)
        {
            MyFirstParallelCompressorAudioProcessor processor;
            useFlatCompressor (processor, 0.0f, 1.5f);
            setParameterValue (processor, ParamIDs::crush, crushPercent);
            setParameterValue (processor, ParamIDs::listen, 1.0f);

            prepare (processor);

            auto buffer = makeSine (1000.0, 0.4, 0.9f);
            processAll (processor, buffer);

            return peakOf (buffer, 0);
        };

        const auto clean = peakFor (0.0f);
        const auto crushed = peakFor (100.0f);

        check (std::abs (juce::Decibels::gainToDecibels (clean) - juce::Decibels::gainToDecibels (0.9f)) < 1.0f,
               "crush at 0 % leaves the compressed path at unity");
        check (crushed < clean * 0.5f, "crush at 100 % saturates the compressed path hard");
    }

    //==========================================================================
    // Listen solos the compressed path and can expose only what it adds.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -30.0f, 10.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);

        prepare (processor);

        auto wetBuffer = makeSine (1000.0, 0.4, 1.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        processAll (processor, wetBuffer);

        check (steadyRmsDb (wetBuffer, 0) < -25.0,
               "the compressed solo is heard even with mix at 0 %");

        auto deltaBuffer = makeSine (1000.0, 0.4, 0.01f);
        setParameterValue (processor, ParamIDs::listen, 2.0f);

        processAll (processor, deltaBuffer);

        check (steadyRmsDb (deltaBuffer, 0) < -45.0,
               "the delta of an uncompressed tone is near silence");

        auto loudDelta = makeSine (1000.0, 0.4, 1.0f);
        processAll (processor, loudDelta);

        check (steadyRmsDb (loudDelta, 0) > -35.0,
               "the delta of a squashed tone is what the compressor removes");
    }

    //==========================================================================
    // Both channels share one gain, so a loud left side ducks the right one.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -30.0f, 10.0f);
        setParameterValue (processor, ParamIDs::listen, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.4, 1.0f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.01f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto rightDelta = steadyRmsDb (buffer, 1) - steadyRmsDb (reference, 1);

        check (rightDelta < -20.0,
               "a loud left channel ducks the quiet right one by the same gain");
    }

    //==========================================================================
    // Object-level checks: mono, silence, extreme settings.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        useFlatCompressor (processor, -30.0f, 10.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, 1);

        juce::AudioBuffer<float> mono (1, (int) (sampleRate * 0.4));
        fillWithSine (mono, 1000.0, sampleRate);
        mono.applyGain (0.5f);

        processAll (processor, mono);

        bool finite = true;

        for (int i = 0; i < mono.getNumSamples(); ++i)
            finite = finite && std::isfinite (mono.getSample (0, i));

        check (finite && mono.getMagnitude (0, 0, mono.getNumSamples()) < 1.0f,
               "a mono buffer is compressed and stays bounded");

        // The wet path keeps one filter state per channel, so a mono buffer has
        // to match the left channel of an identical stereo buffer. Processing
        // the mono signal twice would step that state twice per sample.
        {
            MyFirstParallelCompressorAudioProcessor stereoProcessor;
            useFlatCompressor (stereoProcessor, -30.0f, 10.0f);
            setParameterValue (stereoProcessor, ParamIDs::mix, 100.0f);
            prepare (stereoProcessor, 2);

            juce::AudioBuffer<float> dual (2, mono.getNumSamples());
            fillWithSine (dual, 1000.0, sampleRate);
            dual.applyGain (0.5f);

            processAll (stereoProcessor, dual);

            auto maxDelta = 0.0f;

            for (int i = 0; i < mono.getNumSamples(); ++i)
                maxDelta = juce::jmax (maxDelta, std::abs (mono.getSample (0, i) - dual.getSample (0, i)));

            check (maxDelta < 1.0e-6f, "mono matches the left channel of the same stereo signal");
        }

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();

        processAll (processor, silence);

        const auto settledStart = silence.getNumSamples() * 3 / 4;
        const auto settledLength = silence.getNumSamples() - settledStart;

        // The wet high pass is still ringing down at its 20 Hz corner here; the
        // point is that nothing new is generated.
        check (silence.getMagnitude (0, settledStart, settledLength) < 1.0e-4f,
               "silence in produces silence out once the filter tail has settled");

        // Sweep every control while the signal plays.
        auto sweep = makeSine (1000.0, 0.6, 0.9f);
        bool bounded = true;

        for (int block = 0; block < 50; ++block)
        {
            const auto flip = block % 2 == 0;

            setParameterValue (processor, ParamIDs::threshold, flip ? -60.0f : 0.0f);
            setParameterValue (processor, ParamIDs::ratio, flip ? 20.0f : 1.5f);
            setParameterValue (processor, ParamIDs::attack, flip ? 0.1f : 50.0f);
            setParameterValue (processor, ParamIDs::release, flip ? 20.0f : 1000.0f);
            setParameterValue (processor, ParamIDs::highPass, flip ? 20.0f : 400.0f);
            setParameterValue (processor, ParamIDs::crush, flip ? 0.0f : 100.0f);
            setParameterValue (processor, ParamIDs::listen, flip ? 0.0f : 2.0f);

            juce::AudioBuffer<float> view (sweep.getArrayOfWritePointers(),
                                           sweep.getNumChannels(),
                                           block * blockSize, blockSize);
            juce::MidiBuffer midi;
            processor.processBlock (view, midi);

            for (int channel = 0; channel < view.getNumChannels(); ++channel)
                for (int i = 0; i < view.getNumSamples(); ++i)
                {
                    const auto value = view.getSample (channel, i);
                    bounded = bounded && std::isfinite (value) && std::abs (value) < 4.0f;
                }
        }

        check (bounded, "sweeping every control while playing stays finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstParallelCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -22.5f);
        setParameterValue (processor, ParamIDs::ratio, 7.5f);
        setParameterValue (processor, ParamIDs::mix, 65.0f);
        setParameterValue (processor, ParamIDs::listen, 2.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstParallelCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        auto* threshold = apvts.getParameter (ParamIDs::threshold);
        auto* ratio = apvts.getParameter (ParamIDs::ratio);
        auto* mix = apvts.getParameter (ParamIDs::mix);
        auto* listen = apvts.getParameter (ParamIDs::listen);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 22.5f) < 0.2f,
               "the threshold survives a state round-trip");
        check (std::abs (ratio->convertFrom0to1 (ratio->getValue()) - 7.5f) < 0.1f,
               "the ratio survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 65.0f) < 0.2f,
               "the mix survives a state round-trip");
        check (std::abs (listen->convertFrom0to1 (listen->getValue()) - 2.0f) < 0.01f,
               "the listen choice survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstParallelCompressorAudioProcessor processor;

        for (const auto* id : { ParamIDs::threshold, ParamIDs::ratio, ParamIDs::knee,
                                ParamIDs::attack, ParamIDs::release, ParamIDs::highPass,
                                ParamIDs::crush, ParamIDs::wetGain, ParamIDs::mix,
                                ParamIDs::listen })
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
        MyFirstParallelCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstParallelCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstParallelCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 460);

            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* crushSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("crushSlider"));
            auto* listenBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("listenBox"));

            check (mixSlider != nullptr && thresholdSlider != nullptr && crushSlider != nullptr
                       && listenBox != nullptr,
                   "the mix, threshold and crush knobs and the listen menu are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 460,
                   "560x460 is the smallest size the layout allows");

            if (mixSlider != nullptr && thresholdSlider != nullptr
                && crushSlider != nullptr && listenBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -18.0f);
                setParameterValue (editorProcessor, ParamIDs::mix, 35.0f);
                setParameterValue (editorProcessor, ParamIDs::crush, 70.0f);
                setParameterValue (editorProcessor, ParamIDs::listen, 1.0f);

                check (std::abs (thresholdSlider->getValue() + 18.0) < 0.2,
                       "the threshold parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 35.0) < 0.2,
                       "the mix parameter reaches its knob");
                check (std::abs (crushSlider->getValue() - 70.0) < 0.5,
                       "the crush parameter reaches its knob");
                check (listenBox->getSelectedItemIndex() == 1,
                       "the listen parameter reaches its menu");

                check (! thresholdSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
