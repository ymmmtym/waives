// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <array>
#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstDynamicWidthAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setParameters (MyFirstDynamicWidthAudioProcessor& processor,
                        float width, float dynamics = 0.0f, float threshold = -20.0f,
                        float attack = 10.0f, float release = 200.0f,
                        float bassMono = 0.0f, float output = 0.0f)
    {
        setParameterValue (processor, ParamIDs::width, width);
        setParameterValue (processor, ParamIDs::dynamics, dynamics);
        setParameterValue (processor, ParamIDs::threshold, threshold);
        setParameterValue (processor, ParamIDs::attack, attack);
        setParameterValue (processor, ParamIDs::release, release);
        setParameterValue (processor, ParamIDs::bassMono, bassMono);
        setParameterValue (processor, ParamIDs::output, output);
    }

    void prepare (MyFirstDynamicWidthAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDynamicWidthAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeMonoSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // Tone on the left only: mid carries half the tone, side carries the other
    // half, so the side level scales directly with the amplitude.
    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.clear (1, 0, buffer.getNumSamples());
        return buffer;
    }

    // Pure side content: the mid signal is empty.
    juce::AudioBuffer<float> makeOutOfPhaseSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        auto buffer = makeMonoSine (frequency, seconds, amplitude);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
        return buffer;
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

    // The second half of the buffer: past the smoothing and detector start-up.
    int steadyStart (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() / 2;
    }

    int steadyLength (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getNumSamples() - steadyStart (buffer);
    }

    double sideChangeDb (const juce::AudioBuffer<float>& reference,
                         const juce::AudioBuffer<float>& processed)
    {
        return sideRmsDb (processed, steadyStart (processed), steadyLength (processed))
               - sideRmsDb (reference, steadyStart (reference), steadyLength (reference));
    }
}

int main()
{
    //==========================================================================
    // 100 % width with the dynamics off has to be a transparent passthrough.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 100.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (1000.0, 0.6, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "100 % width with no dynamics passes the signal through");
    }

    //==========================================================================
    // The static width scales only the side signal.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 200.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (1000.0, 0.6, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = sideChangeDb (reference, buffer);
        const auto midDelta = midRmsDb (buffer, steadyStart (buffer), steadyLength (buffer))
                              - midRmsDb (reference, steadyStart (reference), steadyLength (reference));

        const auto message = juce::String ("200 % width doubles the side signal (")
                                 + juce::String (change, 2) + " dB)";

        check (std::abs (change - 6.0206) < 0.15, message.toRawUTF8());
        check (std::abs (midDelta) < 0.05, "the static width leaves the mid signal alone");
    }

    //==========================================================================
    // 0 % width is mono, with the mid signal preserved.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 0.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (1000.0, 0.6, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        float widest = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            widest = juce::jmax (widest, std::abs (buffer.getSample (0, i)
                                                   - buffer.getSample (1, i)));

        const auto midDelta = midRmsDb (buffer, steadyStart (buffer), steadyLength (buffer))
                              - midRmsDb (reference, steadyStart (reference), steadyLength (reference));

        check (widest < 1.0e-7f, "0 % width collapses the output to mono");
        check (std::abs (midDelta) < 0.05, "the mono sum keeps the input level");
    }

    //==========================================================================
    // The dynamics stage opens quiet side content and leaves loud side content
    // at the static width.
    {
        const auto changeFor = [] (float amplitude)
        {
            MyFirstDynamicWidthAudioProcessor processor;
            setParameters (processor, 100.0f, 100.0f, -20.0f, 5.0f, 100.0f);
            prepare (processor);

            auto buffer = makeLeftOnlySine (1000.0, 1.0, amplitude);
            const auto reference = buffer;

            processAll (processor, buffer);

            return sideChangeDb (reference, buffer);
        };

        const auto quiet = changeFor (0.02f);   // side peaks at -40 dBFS
        const auto loud  = changeFor (0.8f);    // side peaks at -8 dBFS

        const auto quietMessage = juce::String ("quiet side content opens up (")
                                      + juce::String (quiet, 2) + " dB)";

        check (quiet > 4.0, quietMessage.toRawUTF8());
        check (std::abs (loud) < 0.5, "loud side content stays at the static width");
        check (quiet > loud + 3.0, "the dynamic opening follows the side level");
    }

    //==========================================================================
    // Bass mono keeps the low side content in the centre and leaves the top
    // alone.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 100.0f, 0.0f, -20.0f, 10.0f, 200.0f, 200.0f);
        prepare (processor);

        auto low = makeOutOfPhaseSine (60.0, 0.8, 0.4f);
        const auto lowReference = low;

        processAll (processor, low);

        check (sideChangeDb (lowReference, low) < -15.0,
               "bass mono removes 60 Hz side content");

        auto high = makeOutOfPhaseSine (5000.0, 0.8, 0.4f);
        const auto highReference = high;

        processAll (processor, high);

        check (std::abs (sideChangeDb (highReference, high)) < 0.3,
               "bass mono leaves 5 kHz side content alone");
    }

    //==========================================================================
    // The output trim scales both channels.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 100.0f, 0.0f, -20.0f, 10.0f, 200.0f, 0.0f, -6.0f);
        prepare (processor);

        auto buffer = makeLeftOnlySine (1000.0, 0.6, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto change = sideChangeDb (reference, buffer);
        const auto message = juce::String ("the output trim applies -6 dB (")
                                 + juce::String (change, 2) + " dB)";

        check (std::abs (change + 6.0206) < 0.15, message.toRawUTF8());
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 0.0f, 100.0f, -20.0f, 10.0f, 200.0f, 200.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeLeftOnlySine (100.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the signal through");

        auto hostBuffer = makeLeftOnlySine (100.0, 0.5);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // A mono layout has no side signal, so the processor must not touch it.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 200.0f, 100.0f, -20.0f, 10.0f, 200.0f, 120.0f);

        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 80.0, sampleRate);

        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "a mono buffer passes through unchanged");
    }

    //==========================================================================
    // Silence stays silent and the widest setting stays finite.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 200.0f, 100.0f, 0.0f, 1.0f, 1000.0f, 500.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();

        processAll (processor, silence);

        bool silent = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                silent = silent && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (silent, "silence in produces silence out");

        auto buffer = makeLeftOnlySine (100.0, 0.5, 1.0f);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::bassMono, block % 2 == 0 ? 20.0f : 500.0f);
            setParameterValue (processor, ParamIDs::width, block % 3 == 0 ? 200.0f : 0.0f);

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

        check (finite && peak < 10.0f, "extreme settings and rapid changes stay finite");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDynamicWidthAudioProcessor processor;
        setParameters (processor, 150.0f, 40.0f, -30.0f, 25.0f, 350.0f, 240.0f, -3.5f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDynamicWidthAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto realValueOf = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (realValueOf (ParamIDs::width) - 150.0f) < 0.1f,
               "the width survives a state round-trip");
        check (std::abs (realValueOf (ParamIDs::dynamics) - 40.0f) < 0.1f,
               "the dynamics survive a state round-trip");
        check (std::abs (realValueOf (ParamIDs::threshold) + 30.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (realValueOf (ParamIDs::bassMono) - 240.0f) < 0.5f,
               "the bass mono frequency survives a state round-trip");
        check (std::abs (realValueOf (ParamIDs::output) + 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstDynamicWidthAudioProcessor processor;

        for (const auto* id : { ParamIDs::width, ParamIDs::dynamics, ParamIDs::threshold,
                                ParamIDs::attack, ParamIDs::release, ParamIDs::bassMono,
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
    // Editor smoke test: the controls exist, point at their parameters and do
    // not collide at the smallest allowed size.
    {
        MyFirstDynamicWidthAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDynamicWidthAudioProcessorEditor> editor (
            static_cast<MyFirstDynamicWidthAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 300);

            std::array<juce::Slider*, 7> sliders {};

            const char* ids[] = { ParamIDs::width, ParamIDs::dynamics, ParamIDs::threshold,
                                  ParamIDs::attack, ParamIDs::release, ParamIDs::bassMono,
                                  ParamIDs::output };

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
                       && constrainer->getMinimumWidth() == 640
                       && constrainer->getMinimumHeight() == 300,
                   "640x300 is the smallest size the layout allows");

            bool separated = true;

            for (size_t first = 0; first < sliders.size(); ++first)
                for (size_t second = first + 1; second < sliders.size(); ++second)
                    if (sliders[first] != nullptr && sliders[second] != nullptr)
                        separated = separated
                                    && ! sliders[first]->getBounds().intersects (sliders[second]->getBounds());

            check (separated, "the knobs do not overlap at the smallest size");

            setParameterValue (editorProcessor, ParamIDs::width, 160.0f);

            check (sliders[0] != nullptr
                       && std::abs ((float) sliders[0]->getValue() - 160.0f) < 1.0f,
                   "the width knob follows its parameter");
        }
    }

    return report();
}
