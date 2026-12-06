// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <initializer_list>
#include <memory>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Hosts supply the tempo through the play head; a fixed one makes the
    // tempo-sync path testable without a transport.
    class FixedTempoPlayHead final : public juce::AudioPlayHead
    {
    public:
        explicit FixedTempoPlayHead (double tempoToReport) : tempo (tempoToReport) {}

        using PositionResult = decltype (std::declval<const juce::AudioPlayHead&>().getPosition());

        PositionResult getPosition() const override
        {
            PositionInfo info;
            info.setBpm (tempo);
            info.setIsPlaying (true);
            return info;
        }

    private:
        double tempo;
    };

    void setParameterValue (MyFirstAutoPanAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoPanAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoPanAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeDc (double seconds, float value = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), value,
                                               buffer.getNumSamples());

        return buffer;
    }

    juce::AudioBuffer<float> makeStereo (double leftFrequency,
                                         double rightFrequency,
                                         double rightPhase,
                                         double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            left[i]  = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi
                                               * leftFrequency * i / sampleRate));
            right[i] = (float) (0.25 * std::sin (2.0 * juce::MathConstants<double>::pi
                                                * rightFrequency * i / sampleRate + rightPhase));
        }

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    double tailRms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        return rms (buffer, channel, start, buffer.getNumSamples() - start);
    }

    // Constant-power pan keeps L^2 + R^2 at twice the input power. Checking it
    // sample by sample catches a gain law that drifts during the sweep.
    float largestPowerError (const juce::AudioBuffer<float>& buffer, float expected)
    {
        float largest = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto left  = buffer.getSample (0, i);
            const auto right = buffer.getSample (1, i);
            largest = juce::jmax (largest, std::abs (left * left + right * right - expected));
        }

        return largest;
    }
}

int main()
{
    //==========================================================================
    // Depth 0 % is the identity: the constant-power law is exactly 1 at the
    // centre, so this has to be bit-exact rather than merely close.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "depth 0 % passes the signal through unchanged");
    }

    //==========================================================================
    // A 1 Hz sweep on a DC input exposes the gain law directly: at the quarter
    // cycle the image is hard right, at three quarters it is hard left.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::rate, 1.0f);
        prepare (processor);

        auto buffer = makeDc (1.0);
        processAll (processor, buffer);

        const auto inputLevel = 0.5f;
        const auto fullGain = inputLevel * juce::MathConstants<float>::sqrt2;

        check (std::abs (buffer.getSample (0, 0) - inputLevel) < 1.0e-4f
                   && std::abs (buffer.getSample (1, 0) - inputLevel) < 1.0e-4f,
               "the sweep starts at the centre");

        check (std::abs (buffer.getSample (0, 12000)) < 0.02f
                   && std::abs (buffer.getSample (1, 12000) - fullGain) < 0.02f,
               "a quarter cycle in the image is hard right");

        check (std::abs (buffer.getSample (0, 36000) - fullGain) < 0.02f
                   && std::abs (buffer.getSample (1, 36000)) < 0.02f,
               "three quarters in the image is hard left");

        check (largestPowerError (buffer, 2.0f * inputLevel * inputLevel) < 1.0e-4f,
               "the pan law keeps the power constant through the sweep");
    }

    //==========================================================================
    // Center biases the sweep, and with no depth it is a plain static pan.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::centre, 100.0f);
        prepare (processor);

        auto buffer = makeDc (0.2);
        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, 100)) < 1.0e-4f,
               "center 100 % mutes the left channel");
        check (std::abs (buffer.getSample (1, 100) - 0.5f * juce::MathConstants<float>::sqrt2) < 1.0e-4f,
               "center 100 % sends the right channel to +3 dB");
    }

    //==========================================================================
    // Mix 0 % is the dry signal even while the sweep is running at full depth.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal");
    }

    //==========================================================================
    // The bypass parameter and the host bypass are separate code paths.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeStereo (440.0, 660.0, 0.7, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor);

        auto warmup = makeDc (0.3);
        processAll (processor, warmup);

        auto buffer = makeDc (0.5);
        processAll (processor, buffer, true);

        // The crossfade takes 20 ms, so compare the tail only.
        check (std::abs (tailRms (buffer, 0) - 0.5) < 0.01
                   && std::abs (tailRms (buffer, 1) - 0.5) < 0.01,
               "processBlockBypassed crossfades back to the dry signal");
    }

    //==========================================================================
    // Tempo sync turns a 120 BPM host and a 1/4 division into a 2 Hz sweep.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::sync, 1.0f);
        setParameterValue (processor, ParamIDs::division, 2.0f);   // 1/4 = one cycle per beat

        FixedTempoPlayHead playHead (120.0);
        processor.setPlayHead (&playHead);

        prepare (processor);

        auto buffer = makeDc (0.5);
        processAll (processor, buffer);

        check (std::abs (processor.getCurrentLfoFrequency() - 2.0) < 0.01,
               "120 BPM at 1/4 resolves to a 2 Hz LFO");

        // At 2 Hz the quarter cycle lands on sample 6000.
        check (std::abs (buffer.getSample (0, 6000)) < 0.02f
                   && std::abs (buffer.getSample (1, 6000) - 0.5f * juce::MathConstants<float>::sqrt2) < 0.02f,
               "the tempo-synced sweep reaches the hard-right point on the beat");

        processor.setPlayHead (nullptr);
    }

    //==========================================================================
    // Without a host tempo the sync path still has to produce a usable sweep.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::sync, 1.0f);
        prepare (processor);

        auto buffer = makeDc (0.1);
        processAll (processor, buffer);

        check (std::abs (processor.getCurrentLfoFrequency() - 2.0) < 0.01,
               "a missing transport falls back to 120 BPM");
    }

    //==========================================================================
    // Square is a different waveform from sine, and the shape is wired through.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::rate, 1.0f);
        setParameterValue (processor, ParamIDs::shape, 2.0f);   // Square
        prepare (processor);

        auto buffer = makeDc (0.5);
        processAll (processor, buffer);

        // An eighth of a cycle in, sine is at 0.707 but a square is already
        // fully right.
        check (std::abs (buffer.getSample (0, 6000)) < 0.02f,
               "square shape reaches full pan an eighth of a cycle in");
    }

    //==========================================================================
    // Panning needs two channels, so mono must pass through untouched.
    {
        MyFirstAutoPanAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mono is left untouched");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstAutoPanAudioProcessor processor;

        struct Case { const char* id; std::initializer_list<float> values; };

        const Case cases[] = {
            { ParamIDs::rate,   { 0.02f, 0.5f, 4.37f, 10.0f } },
            { ParamIDs::depth,  { 0.0f, 12.5f, 100.0f } },
            { ParamIDs::centre, { -100.0f, -12.5f, 0.0f, 100.0f } },
            { ParamIDs::mix,    { 0.0f, 55.5f, 100.0f } },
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
        MyFirstAutoPanAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::rate, 2.5f);
        setParameterValue (processor, ParamIDs::depth, 75.0f);
        setParameterValue (processor, ParamIDs::centre, -25.0f);
        setParameterValue (processor, ParamIDs::mix, 40.0f);
        setParameterValue (processor, ParamIDs::sync, 1.0f);
        setParameterValue (processor, ParamIDs::division, 4.0f);
        setParameterValue (processor, ParamIDs::shape, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstAutoPanAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto realValue = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (realValue (ParamIDs::rate) - 2.5f) < 0.01f, "the rate survives a state round-trip");
        check (std::abs (realValue (ParamIDs::depth) - 75.0f) < 0.1f, "the depth survives a state round-trip");
        check (std::abs (realValue (ParamIDs::centre) + 25.0f) < 0.1f, "the center survives a state round-trip");
        check (std::abs (realValue (ParamIDs::mix) - 40.0f) < 0.1f, "the mix survives a state round-trip");
        check (realValue (ParamIDs::sync) > 0.5f, "tempo sync survives a state round-trip");
        check (std::abs (realValue (ParamIDs::division) - 4.0f) < 0.01f, "the division survives a state round-trip");
        check (std::abs (realValue (ParamIDs::shape) - 1.0f) < 0.01f, "the shape survives a state round-trip");
    }

    //==========================================================================
    // Editor smoke test: the controls exist and point at their parameters.
    {
        MyFirstAutoPanAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstAutoPanAudioProcessorEditor> editor (
            static_cast<MyFirstAutoPanAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (640, 380);

            auto* depthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("depthSlider"));
            auto* centreSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("centreSlider"));
            auto* mixSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));
            auto* divisionBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("divisionBox"));
            auto* syncButton = dynamic_cast<juce::Button*> (editor->findChildWithID ("syncButton"));

            check (depthSlider != nullptr && centreSlider != nullptr && mixSlider != nullptr,
                   "the depth, center and mix knobs are there");
            check (divisionBox != nullptr, "the division box is there");
            check (syncButton != nullptr, "the tempo sync button is there");
        }
    }

    return report();
}
