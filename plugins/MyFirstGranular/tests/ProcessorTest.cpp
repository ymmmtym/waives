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

    void setParameterValue (MyFirstGranularAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstGranularAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstGranularAudioProcessor& processor,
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

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                           * frequency * (double) i / sampleRate);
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

    float peakLevel (const juce::AudioBuffer<float>& buffer)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    // Positive-going cycles with hysteresis, so the grain window fading through
    // zero near a boundary is not counted as extra crossings.
    int countCycles (const juce::AudioBuffer<float>& buffer, int channel,
                     int start, int length, float threshold = 0.05f)
    {
        int cycles = 0;
        bool high = false;

        for (int i = 0; i < length; ++i)
        {
            const auto value = buffer.getSample (channel, start + i);

            if (! high && value > threshold)
            {
                high = true;
                ++cycles;
            }
            else if (high && value < -threshold)
            {
                high = false;
            }
        }

        return cycles;
    }

    bool channelsMatch (const juce::AudioBuffer<float>& buffer, float tolerance = 1.0e-6f)
    {
        if (buffer.getNumChannels() < 2)
            return true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > tolerance)
                return false;

        return true;
    }

    void setAllParameters (MyFirstGranularAudioProcessor& processor,
                           float sizeMs, float density, float pitch,
                           float spread, float mix)
    {
        setParameterValue (processor, ParamIDs::size, sizeMs);
        setParameterValue (processor, ParamIDs::density, density);
        setParameterValue (processor, ParamIDs::pitch, pitch);
        setParameterValue (processor, ParamIDs::spread, spread);
        setParameterValue (processor, ParamIDs::mix, mix);
    }
}

int main()
{
    //==========================================================================
    // Mix 0 must be a bit-transparent passthrough: no grain cloud at all.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 is a bit-exact passthrough");
    }

    //==========================================================================
    // The bypass parameter and the host bypass both fade to the dry signal.
    {
        for (int hostBypass = 0; hostBypass < 2; ++hostBypass)
        {
            MyFirstGranularAudioProcessor processor;
            setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 100.0f);
            setParameterValue (processor, ParamIDs::bypass, hostBypass == 1 ? 0.0f : 1.0f);
            prepare (processor);

            auto buffer = makeSine (220.0, 0.6);
            auto reference = buffer;

            processAll (processor, buffer, hostBypass == 1);

            const auto start = buffer.getNumSamples() / 2;
            const auto length = buffer.getNumSamples() - start;

            juce::AudioBuffer<float> tail (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            juce::AudioBuffer<float> referenceTail (reference.getArrayOfWritePointers(),
                                                    reference.getNumChannels(), start, length);

            check (buffersMatch (tail, referenceTail),
                   hostBypass == 1 ? "the host bypass path is transparent after the fade"
                                   : "the bypass parameter is transparent after the fade");
        }
    }

    //==========================================================================
    // Silence in, silence out: an empty ring must not invent anything.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 20.0f, 7.0f, 100.0f, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        buffer.clear();

        processAll (processor, buffer);

        check (peakLevel (buffer) <= 0.0f, "silence stays silent at full wet");
    }

    //==========================================================================
    // A tone at full wet has to come out as a grain cloud at a sane level.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto level = rmsDb (buffer, 0, start, length);
        const auto rightLevel = rmsDb (buffer, 1, start, length);

        check (allFinite (buffer), "the grain cloud stays finite");
        check (level > -20.0 && level < 0.0,
               (juce::String ("the left cloud sits at ") + juce::String (level, 1) + " dBFS").toRawUTF8());
        check (rightLevel > -20.0 && rightLevel < 0.0,
               "the right cloud is at a comparable level");
        check (peakLevel (buffer) < 2.0f, "the grain cloud does not blow up");
    }

    //==========================================================================
    // Pitch is a grain playback rate: +12 semitones doubles the cycle count and
    // 0 semitones leaves it alone.
    {
        for (const auto pitch : { 0.0f, 12.0f })
        {
            MyFirstGranularAudioProcessor processor;
            setAllParameters (processor, 200.0f, 20.0f, pitch, 0.0f, 100.0f);
            prepare (processor);

            auto buffer = makeSine (100.0, 3.0);
            processAll (processor, buffer);

            const auto start = (int) sampleRate;
            const auto length = buffer.getNumSamples() - start;
            const auto cycles = countCycles (buffer, 0, start, length);

            // 2 s at 100 Hz is 200 cycles; +12 semitones doubles it.
            const auto expected = pitch > 0.5f ? 400 : 200;
            const auto tolerance = (int) (0.15 * (double) expected);

            const auto message = juce::String ("pitch ")
                                     + (pitch > 0.5f ? "+12" : "0")
                                     + " st measures " + juce::String (cycles)
                                     + " cycles (expected " + juce::String (expected) + ")";

            check (std::abs (cycles - expected) < tolerance, message.toRawUTF8());
        }
    }

    //==========================================================================
    // Stereo spread: 0 % keeps both channels identical, 100 % decorrelates them.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 100.0f, 20.0f, 0.0f, 0.0f, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        processAll (processor, buffer);

        check (channelsMatch (buffer), "spread 0 % keeps the image mono");
    }

    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 100.0f, 20.0f, 0.0f, 100.0f, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        check (! channelsMatch (buffer) && sideRmsDb (buffer, start, length) > -30.0,
               "spread 100 % decorrelates the two channels");
    }

    //==========================================================================
    // A mono layout has to work, and a block longer than the prepared one has
    // to be split into chunks instead of reading past the wet buffer.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 100.0f);
        prepare (processor, 1);

        auto buffer = makeSine (330.0, 0.5, 0.5f, 1);
        processAll (processor, buffer);

        check (allFinite (buffer) && peakLevel (buffer) > 0.01f,
               "the mono layout produces a grain cloud");
    }

    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize * 40);
        fillWithSine (buffer);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        check (allFinite (buffer) && peakLevel (buffer) > 0.01f,
               "a block four times the prepared size is processed in chunks");
    }

    //==========================================================================
    // Sweeping every grain parameter while audio plays must stay finite.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 120.0f, 12.0f, 0.0f, 50.0f, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        bool finite = true;
        auto peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::size, block % 2 == 0 ? 10.0f : 300.0f);
            setParameterValue (processor, ParamIDs::density, block % 2 == 0 ? 1.0f : 60.0f);
            setParameterValue (processor, ParamIDs::pitch, block % 2 == 0 ? -12.0f : 12.0f);
            setParameterValue (processor, ParamIDs::spread, block % 2 == 0 ? 0.0f : 100.0f);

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

        check (finite && peak < 4.0f, "rapid grain parameter changes stay finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstGranularAudioProcessor processor;
        setAllParameters (processor, 95.0f, 7.0f, 7.0f, 30.0f, 70.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstGranularAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto valueOf = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::size) - 95.0f) < 0.5f,
               "the grain size survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::density) - 7.0f) < 0.1f,
               "the density survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::pitch) - 7.0f) < 0.01f,
               "the pitch survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::spread) - 30.0f) < 0.1f,
               "the spread survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::mix) - 70.0f) < 0.1f,
               "the mix survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstGranularAudioProcessor processor;

        for (const auto* id : { ParamIDs::size, ParamIDs::density, ParamIDs::pitch,
                                ParamIDs::spread, ParamIDs::mix, ParamIDs::bypass })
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
        MyFirstGranularAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstGranularAudioProcessorEditor> editor (
            static_cast<MyFirstGranularAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 300);

            auto* sizeSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("sizeSlider"));
            auto* densitySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("densitySlider"));
            auto* pitchSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("pitchSlider"));
            auto* spreadSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("spreadSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (sizeSlider != nullptr && densitySlider != nullptr && pitchSlider != nullptr
                       && spreadSlider != nullptr && mixSlider != nullptr,
                   "all five grain knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 300,
                   "620x300 is the smallest size the layout allows");

            if (sizeSlider != nullptr && densitySlider != nullptr && pitchSlider != nullptr
                && spreadSlider != nullptr && mixSlider != nullptr)
            {
                setAllParameters (editorProcessor, 180.0f, 24.0f, 5.0f, 80.0f, 40.0f);

                check (std::abs (sizeSlider->getValue() - 180.0) < 0.5,
                       "the size parameter reaches its knob");
                check (std::abs (densitySlider->getValue() - 24.0) < 0.1,
                       "the density parameter reaches its knob");
                check (std::abs (pitchSlider->getValue() - 5.0) < 0.01,
                       "the pitch parameter reaches its knob");
                check (std::abs (spreadSlider->getValue() - 80.0) < 0.1,
                       "the spread parameter reaches its knob");
                check (std::abs (mixSlider->getValue() - 40.0) < 0.1,
                       "the mix parameter reaches its knob");

                check (! sizeSlider->getBounds().intersects (densitySlider->getBounds())
                           && ! densitySlider->getBounds().intersects (pitchSlider->getBounds())
                           && ! spreadSlider->getBounds().intersects (mixSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
