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

    void setParameterValue (MyFirstMidSideCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMidSideCompressorAudioProcessor& processor,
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

    // Identical channels: the side signal is exactly zero.
    juce::AudioBuffer<float> makeMidOnlySine (double frequency, double seconds, float amplitude)
    {
        return makeSine (frequency, seconds, amplitude, 2);
    }

    // Opposite channels: the mid signal is exactly zero.
    juce::AudioBuffer<float> makeSideOnlySine (double frequency, double seconds, float amplitude)
    {
        auto buffer = makeSine (frequency, seconds, amplitude, 2);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
        return buffer;
    }

    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double seconds, float amplitude)
    {
        auto buffer = makeSine (frequency, seconds, amplitude, 2);
        buffer.clear (1, 0, buffer.getNumSamples());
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

    double midRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto mid = 0.5 * ((double) buffer.getSample (0, start + i)
                                    + (double) buffer.getSample (1, start + i));
            sum += mid * mid;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    double sideRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto side = 0.5 * ((double) buffer.getSample (0, start + i)
                                     - (double) buffer.getSample (1, start + i));
            sum += side * side;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    // The second half of the buffer: past the envelope's start-up transient.
    int steadyStart (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }
    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    // Both paths at 1:1 and a fully wet mix: the M/S round trip has to be
    // transparent apart from float rounding.
    void setUnityCurves (MyFirstMidSideCompressorAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::midThreshold, -30.0f);
        setParameterValue (processor, ParamIDs::midRatio, 1.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -30.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 1.0f);
        setParameterValue (processor, ParamIDs::attack, 10.0f);
        setParameterValue (processor, ParamIDs::release, 150.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
    }
}

int main()
{
    //==========================================================================
    // A 1:1 curve on both paths must be transparent.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "1:1 on both paths leaves the stereo signal alone");
    }

    //==========================================================================
    // Static curve: peak -10 dBFS, threshold -30 dB, ratio 4:1 pulls the
    // centre down by 0.75 * 20 dB = 15 dB.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -30.0f);
        setParameterValue (processor, ParamIDs::midRatio, 4.0f);
        prepare (processor);

        auto buffer = makeMidOnlySine (440.0, 0.8, 0.316f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = steadyLength (buffer);
        const auto change = rmsDb (buffer, 0, start, length) - rmsDb (reference, 0, start, length);

        check (std::abs (change + 15.0) < 1.5,
               "mid 4:1 at 20 dB over threshold reduces the centre by about 15 dB");

        const auto sideChange = sideRmsDb (buffer, start, length)
                                - sideRmsDb (reference, start, length);
        check (std::abs (sideChange) < 0.01, "the side path stays untouched");
    }

    //==========================================================================
    // The side path compresses the stereo difference on its own.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::sideThreshold, -30.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 4.0f);
        prepare (processor);

        auto buffer = makeSideOnlySine (440.0, 0.8, 0.316f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = steadyLength (buffer);
        const auto change = sideRmsDb (buffer, start, length)
                            - sideRmsDb (reference, start, length);

        check (std::abs (change + 15.0) < 1.5,
               "side 4:1 at 20 dB over threshold reduces the difference by about 15 dB");

        const auto midChange = midRmsDb (buffer, start, length)
                               - midRmsDb (reference, start, length);
        check (std::abs (midChange) < 0.01, "the mid path stays untouched");
    }

    //==========================================================================
    // Independent paths: a hard centre setting must not touch pure side
    // material, and a hard side setting must not touch pure centre material.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::midRatio, 10.0f);
        prepare (processor);

        auto buffer = makeSideOnlySine (220.0, 0.5, 0.6f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "centre compression leaves a pure side signal alone");
    }

    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::sideThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 10.0f);
        prepare (processor);

        auto buffer = makeMidOnlySine (220.0, 0.5, 0.6f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "side compression leaves a pure centre signal alone");
    }

    //==========================================================================
    // Left-only material carries half in the mid and half in the side, so side
    // compression narrows the image without touching the centre.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::sideThreshold, -30.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 4.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.8, 0.6f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = steadyLength (buffer);

        const auto midChange = midRmsDb (buffer, start, length)
                               - midRmsDb (reference, start, length);
        const auto sideChange = sideRmsDb (buffer, start, length)
                                - sideRmsDb (reference, start, length);

        check (std::abs (midChange) < 0.2, "side compression keeps the centre level");
        check (sideChange < -10.0, "side compression pulls the hard-panned image in");
    }

    //==========================================================================
    // Bypass and a dry mix are both exact passthroughs.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::midRatio, 10.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 10.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");

        MyFirstMidSideCompressorAudioProcessor mixProcessor;
        setUnityCurves (mixProcessor);
        setParameterValue (mixProcessor, ParamIDs::midThreshold, -60.0f);
        setParameterValue (mixProcessor, ParamIDs::midRatio, 10.0f);
        setParameterValue (mixProcessor, ParamIDs::sideThreshold, -60.0f);
        setParameterValue (mixProcessor, ParamIDs::sideRatio, 10.0f);
        setParameterValue (mixProcessor, ParamIDs::mix, 0.0f);
        prepare (mixProcessor);

        auto mixBuffer = makeLeftOnlySine (440.0, 0.5, 0.5f);
        const auto mixReference = mixBuffer;

        processAll (mixProcessor, mixBuffer);
        check (buffersMatch (mixBuffer, mixReference), "mix 0 % passes the signal through");
    }

    //==========================================================================
    // A mono buffer has no side signal, so the side controls must not matter.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::sideThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 10.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 440.0, sampleRate);
        buffer.applyGain (0.5f);

        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "a mono buffer only sees the centre path and passes unchanged");
    }

    //==========================================================================
    // Silence stays silent and extreme settings stay finite.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setUnityCurves (processor);
        setParameterValue (processor, ParamIDs::midThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::midRatio, 10.0f);
        setParameterValue (processor, ParamIDs::sideThreshold, -60.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 10.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();
        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");

        auto buffer = makeLeftOnlySine (100.0, 0.5, 0.7f);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::midRatio, block % 2 == 0 ? 1.0f : 10.0f);
            setParameterValue (processor, ParamIDs::sideRatio, block % 2 == 0 ? 10.0f : 1.0f);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(),
                                           block * blockSize, blockSize);
            juce::MidiBuffer midi;
            processor.processBlock (view, midi);

            for (int channel = 0; channel < view.getNumChannels(); ++channel)
                for (int i = 0; i < view.getNumSamples(); ++i)
                {
                    const auto value = view.getSample (channel, i);
                    finite = finite && std::isfinite (value);
                    peak = juce::jmax (peak, std::abs (value));
                }
        }

        check (finite && peak < 2.0f, "sweeping the ratios stays finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMidSideCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midThreshold, -24.0f);
        setParameterValue (processor, ParamIDs::midRatio, 3.5f);
        setParameterValue (processor, ParamIDs::sideThreshold, -12.0f);
        setParameterValue (processor, ParamIDs::sideRatio, 6.0f);
        setParameterValue (processor, ParamIDs::attack, 20.0f);
        setParameterValue (processor, ParamIDs::release, 400.0f);
        setParameterValue (processor, ParamIDs::mix, 65.0f);
        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMidSideCompressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto read = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (read (ParamIDs::midThreshold) + 24.0f) < 0.1f,
               "the mid threshold survives a state round-trip");
        check (std::abs (read (ParamIDs::midRatio) - 3.5f) < 0.1f,
               "the mid ratio survives a state round-trip");
        check (std::abs (read (ParamIDs::sideThreshold) + 12.0f) < 0.1f,
               "the side threshold survives a state round-trip");
        check (std::abs (read (ParamIDs::sideRatio) - 6.0f) < 0.1f,
               "the side ratio survives a state round-trip");
        check (std::abs (read (ParamIDs::attack) - 20.0f) < 0.5f,
               "the attack survives a state round-trip");
        check (std::abs (read (ParamIDs::release) - 400.0f) < 5.0f,
               "the release survives a state round-trip");
        check (std::abs (read (ParamIDs::mix) - 65.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMidSideCompressorAudioProcessor processor;

        for (const auto* id : { ParamIDs::midThreshold, ParamIDs::midRatio,
                                ParamIDs::sideThreshold, ParamIDs::sideRatio,
                                ParamIDs::attack, ParamIDs::release, ParamIDs::mix })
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
        MyFirstMidSideCompressorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMidSideCompressorAudioProcessorEditor> editor (
            static_cast<MyFirstMidSideCompressorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            const char* ids[] = { ParamIDs::midThreshold, ParamIDs::midRatio,
                                  ParamIDs::sideThreshold, ParamIDs::sideRatio,
                                  ParamIDs::attack, ParamIDs::release, ParamIDs::mix };

            std::array<juce::Slider*, 7> sliders {};

            bool allFound = true;

            for (size_t index = 0; index < sliders.size(); ++index)
            {
                sliders[index] = dynamic_cast<juce::Slider*> (
                    editor->findChildWithID (juce::String (ids[index]) + "Slider"));
                allFound = allFound && sliders[index] != nullptr;
            }

            check (allFound, "all seven knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (allFound)
            {
                setParameterValue (editorProcessor, ParamIDs::midRatio, 5.5f);
                setParameterValue (editorProcessor, ParamIDs::mix, 40.0f);

                check (std::abs (sliders[1]->getValue() - 5.5) < 0.05,
                       "the mid ratio parameter reaches its knob");
                check (std::abs (sliders[6]->getValue() - 40.0) < 0.1,
                       "the mix parameter reaches its knob");

                bool overlap = false;

                for (size_t a = 0; a < sliders.size(); ++a)
                    for (size_t b = a + 1; b < sliders.size(); ++b)
                        overlap = overlap || sliders[a]->getBounds().intersects (sliders[b]->getBounds());

                check (! overlap, "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
