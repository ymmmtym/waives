// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstPseudoStereoAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPseudoStereoAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstPseudoStereoAudioProcessor& processor,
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

    // Dual mono: both channels carry the same signal, which is what a mono
    // source looks like to a stereo insert.
    juce::AudioBuffer<float> makeMonoSource (double frequency, double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (0.5f);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (1, i, buffer.getSample (0, i));

        return buffer;
    }

    bool buffersMatch (const juce::AudioBuffer<float>& a,
                       const juce::AudioBuffer<float>& b,
                       float tolerance)
    {
        if (a.getNumChannels() != b.getNumChannels()
            || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (std::abs (a.getSample (channel, i) - b.getSample (channel, i)) > tolerance)
                    return false;

        return true;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel)
    {
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = (double) buffer.getSample (channel, i);
            sum += value * value;
        }

        return std::sqrt (sum / juce::jmax (1, buffer.getNumSamples()));
    }

    // (L - R) / 2, the side component of the output.
    double sideRms (const juce::AudioBuffer<float>& buffer)
    {
        double sum = 0.0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto side = 0.5 * ((double) buffer.getSample (0, i)
                                     - (double) buffer.getSample (1, i));
            sum += side * side;
        }

        return std::sqrt (sum / juce::jmax (1, buffer.getNumSamples()));
    }

    // Largest deviation of the mono fold-down from the dry mono sum.
    float monoFoldDownError (const juce::AudioBuffer<float>& output,
                             const juce::AudioBuffer<float>& input)
    {
        float worst = 0.0f;

        for (int i = 0; i < output.getNumSamples(); ++i)
        {
            const auto wetMono = 0.5f * (output.getSample (0, i) + output.getSample (1, i));
            const auto dryMono = 0.5f * (input.getSample (0, i) + input.getSample (1, i));
            worst = juce::jmax (worst, std::abs (wetMono - dryMono));
        }

        return worst;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Width is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "width at 0 % passes the input through bit-exactly");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "mix at 0 % passes the input through bit-exactly");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 0.0f),
               "the bypass parameter passes the input through bit-exactly");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms fade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // The whole point of the complementary comb: the side cancels in the
        // mono sum, so the fold-down is the dry input sample for sample.
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        prepare (processor);

        auto buffer = makeMonoSource (1000.0, 0.200);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (sideRms (buffer) > 0.05,
               "a mono source comes out with a side component");
        check (monoFoldDownError (buffer, reference) < 1.0e-6f,
               "the mono fold-down of the output equals the dry input");
        check (isFinite (buffer), "the widened output stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // Width scales the side linearly: 200 % is twice the side of 100 %.
        const auto sideFor = [] (float width)
        {
            MyFirstPseudoStereoAudioProcessor processor;
            setParameterValue (processor, ParamIDs::width, width);
            prepare (processor);

            auto buffer = makeMonoSource (1000.0, 0.200);
            processAll (processor, buffer);

            return sideRms (buffer);
        };

        const auto half = sideFor (100.0f);
        const auto full = sideFor (200.0f);

        check (half > 0.01 && std::abs (full / half - 2.0) < 0.02,
               "width 200 % produces twice the side of 100 %");
    }

    //--------------------------------------------------------------------------
    {
        // Low cut keeps the bass centred: a 40 Hz tone must produce far less
        // side when the filter sits above it.
        const auto sideFor = [] (float lowCut)
        {
            MyFirstPseudoStereoAudioProcessor processor;
            setParameterValue (processor, ParamIDs::width, 200.0f);
            setParameterValue (processor, ParamIDs::lowCut, lowCut);
            prepare (processor);

            auto buffer = makeMonoSource (40.0, 0.500);
            processAll (processor, buffer);

            return sideRms (buffer);
        };

        const auto open = sideFor (20.0f);
        const auto filtered = sideFor (1000.0f);

        check (filtered < open * 0.2,
               "low cut keeps a 40 Hz tone out of the side signal");
    }

    //--------------------------------------------------------------------------
    {
        // A 5 kHz tone is well above the default 120 Hz low cut, so the side
        // should be about as loud as the input at width 200 %.
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        prepare (processor);

        auto buffer = makeMonoSource (5000.0, 0.200);
        const auto inputLevel = rms (buffer, 0);

        processAll (processor, buffer);

        check (sideRms (buffer) > inputLevel * 1.2,
               "a 5 kHz tone is widened by the default low cut");
    }

    //--------------------------------------------------------------------------
    {
        // The delayed copy is what makes the two channels differ, so the comb
        // delay is measurable on an impulse: the side peak lands `delay` late.
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 10.0f);
        setParameterValue (processor, ParamIDs::width, 200.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4000);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);

        processAll (processor, buffer);

        int sidePeakIndex = 0;
        float sidePeak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto side = std::abs (0.5f * (buffer.getSample (0, i)
                                                - buffer.getSample (1, i)));

            if (side > sidePeak)
            {
                sidePeak = side;
                sidePeakIndex = i;
            }
        }

        // 10 ms at 48 kHz, read back through the high-passed mid.
        check (std::abs (sidePeakIndex - 480) <= 4,
               "the side peak arrives at the comb delay");
        check (buffer.getSample (0, 0) > 0.9f,
               "the dry impulse itself stays in place");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so the displayed strings have to round-trip.
    {
        MyFirstPseudoStereoAudioProcessor processor;

        for (const auto* id : { ParamIDs::delay, ParamIDs::width, ParamIDs::lowCut, ParamIDs::mix })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);
            const auto range = parameter->getNormalisableRange();

            for (const auto fraction : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const auto normalised = juce::jlimit (0.0f, 1.0f, fraction);
                const auto first = parameter->getText (normalised, 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);
                const auto message = juce::String (id) + " text settles: " + first + " -> " + second;

                check (first == second, message.toRawUTF8());
                check (range.contains (back), (juce::String (id) + " parses back in range").toRawUTF8());
            }
        }

        auto* delay = processor.getValueTreeState().getParameter (ParamIDs::delay);
        check (delay->getText (delay->convertTo0to1 (10.0f), 32).contains ("ms"),
               "the delay is shown in milliseconds");
        check (std::abs (delay->convertFrom0to1 (delay->getValueForText ("20 ms")) - 20.0f) < 0.01f,
               "\"20 ms\" parses as twenty milliseconds, not twenty seconds");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 7.5f);
        setParameterValue (processor, ParamIDs::width, 140.0f);
        setParameterValue (processor, ParamIDs::lowCut, 240.0f);
        setParameterValue (processor, ParamIDs::mix, 80.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstPseudoStereoAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto valueOf = [] (MyFirstPseudoStereoAudioProcessor& p, const char* id)
        {
            return p.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (valueOf (restored, ParamIDs::delay) - 7.5f) < 0.01f
                   && std::abs (valueOf (restored, ParamIDs::width) - 140.0f) < 0.01f
                   && std::abs (valueOf (restored, ParamIDs::lowCut) - 240.0f) < 0.5f
                   && std::abs (valueOf (restored, ParamIDs::mix) - 80.0f) < 0.01f
                   && valueOf (restored, ParamIDs::bypass) > 0.5f,
               "the session state restores every parameter");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && sideRms (silence) < 1.0e-9,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPseudoStereoAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

        check (editor != nullptr && editor->getWidth() > 0 && editor->getHeight() > 0,
               "the editor can be created without a host");

        bool foundDelayKnob = false;

        if (editor != nullptr)
            for (auto* child : editor->getChildren())
                if (child->getComponentID() == "delaySlider")
                    foundDelayKnob = true;

        check (foundDelayKnob, "the editor exposes the delay knob");
    }

    //--------------------------------------------------------------------------
    if (failureCount() > 0)
    {
        std::printf ("%d check(s) failed\n", failureCount());
        return 1;
    }

    std::printf ("all checks passed\n");
    return 0;
}
