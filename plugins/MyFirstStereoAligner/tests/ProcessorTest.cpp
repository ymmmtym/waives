// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"
#include "WaivesDsp.h"

#include <cmath>
#include <memory>
#include <vector>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // 20 ms at 48 kHz.
    constexpr int fixedLatency = 960;

    void setParameterValue (MyFirstStereoAlignerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstStereoAlignerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstStereoAlignerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int channels, int length,
                                          int leftOffset, int rightOffset,
                                          float amplitude = 1.0f)
    {
        juce::AudioBuffer<float> buffer (channels, length);
        buffer.clear();

        if (channels > 0)
            buffer.setSample (0, leftOffset, amplitude);

        if (channels > 1)
            buffer.setSample (1, rightOffset, amplitude);

        return buffer;
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int best = 0;
        float bestValue = -1.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = std::abs (buffer.getSample (channel, i));

            if (value > bestValue)
            {
                bestValue = value;
                best = i;
            }
        }

        return best;
    }

    float peakValue (const juce::AudioBuffer<float>& buffer, int channel)
    {
        float best = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            best = juce::jmax (best, std::abs (buffer.getSample (channel, i)));

        return best;
    }

    // Deterministic noise on the left channel; the right channel is the same
    // signal shifted by rightLagSamples (positive: the right channel is late).
    void fillCorrelatedNoise (juce::AudioBuffer<float>& buffer, int rightLagSamples)
    {
        const auto numSamples = buffer.getNumSamples();

        waives::dsp::Noise noise;
        noise.seed (0x5eed1234u);

        std::vector<float> left ((size_t) numSamples, 0.0f);

        for (int i = 0; i < numSamples; ++i)
            left[(size_t) i] = 0.5f * noise.next();

        for (int i = 0; i < numSamples; ++i)
        {
            const auto source = i - rightLagSamples;

            buffer.setSample (0, i, left[(size_t) i]);
            buffer.setSample (1, i, source >= 0 && source < numSamples
                                        ? left[(size_t) source]
                                        : 0.0f);
        }
    }

    bool isDelayedCopy (const juce::AudioBuffer<float>& processed,
                        const juce::AudioBuffer<float>& reference,
                        int delaySamples,
                        float sign = 1.0f,
                        int onlyChannel = -1)
    {
        const auto firstChannel = onlyChannel < 0 ? 0 : onlyChannel;
        const auto lastChannel  = onlyChannel < 0 ? processed.getNumChannels() - 1 : onlyChannel;

        for (int channel = firstChannel; channel <= lastChannel; ++channel)
        {
            for (int i = 0; i < processed.getNumSamples(); ++i)
            {
                const auto expected = i >= delaySamples
                                          ? sign * reference.getSample (channel, i - delaySamples)
                                          : 0.0f;

                if (std::abs (processed.getSample (channel, i) - expected) > 1.0e-6f)
                    return false;
            }
        }

        return true;
    }
}

int main()
{
    //==========================================================================
    // Defaults: a fixed lookahead on both channels and nothing else.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == fixedLatency,
               "20 ms at 48 kHz is reported as 960 samples");
        check (processor.getFixedLatencySamples() == fixedLatency,
               "the fixed lookahead is 960 samples");

        juce::AudioBuffer<float> buffer (2, 2000);
        fillWithSine (buffer, 440.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (isDelayedCopy (buffer, reference, fixedLatency),
               "the default setting is the input delayed by exactly the lookahead");
    }

    //==========================================================================
    // The extra delay lands on the selected channel only, to the sample.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 1.0f);
        setParameterValue (processor, ParamIDs::channel, 0.0f); // Right
        prepare (processor);

        auto buffer = makeImpulse (2, 2200, 0, 0);
        processAll (processor, buffer);

        check (peakIndex (buffer, 0) == fixedLatency,
               "the left channel keeps the lookahead only");
        check (peakIndex (buffer, 1) == fixedLatency + 48,
               "1 ms on the right lands 48 samples later at 48 kHz");
        check (approxEqual (peakValue (buffer, 1), 1.0f, 1.0e-5f),
               "an integer delay keeps the impulse at full level");
    }

    //==========================================================================
    // The same knob can delay the left channel instead.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 0.5f);
        setParameterValue (processor, ParamIDs::channel, 1.0f); // Left
        prepare (processor);

        auto buffer = makeImpulse (2, 2200, 0, 0);
        processAll (processor, buffer);

        check (peakIndex (buffer, 0) == fixedLatency + 24,
               "0.5 ms on the left lands 24 samples later at 48 kHz");
        check (peakIndex (buffer, 1) == fixedLatency,
               "the right channel keeps the lookahead only");
    }

    //==========================================================================
    // A fractional delay splits the impulse between two neighbouring samples
    // instead of rounding it away.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 0.01f); // 0.48 samples
        setParameterValue (processor, ParamIDs::channel, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (2, 2200, 0, 0);
        processAll (processor, buffer);

        const auto first  = buffer.getSample (1, fixedLatency);
        const auto second = buffer.getSample (1, fixedLatency + 1);

        check (std::abs (first - 0.52f) < 0.01f,
               "a 0.48 sample delay leaves 52 % of the impulse on the first sample");
        check (std::abs (second - 0.48f) < 0.01f,
               "the other 48 % moves to the next sample");
        check (std::abs (first + second - 1.0f) < 1.0e-4f,
               "the interpolated impulse keeps its total energy");
    }

    //==========================================================================
    // Polarity: exactly one channel inverted, then both.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::polarity, 1.0f); // Invert right
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 2000);
        fillWithSine (buffer, 220.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (isDelayedCopy (buffer, reference, fixedLatency, 1.0f, 0),
               "invert right leaves the left channel untouched");

        bool rightInverted = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto expected = i >= fixedLatency
                                      ? -reference.getSample (1, i - fixedLatency)
                                      : 0.0f;

            rightInverted = rightInverted
                            && std::abs (buffer.getSample (1, i) - expected) < 1.0e-6f;
        }

        check (rightInverted, "invert right flips the right channel exactly");

        MyFirstStereoAlignerAudioProcessor bothProcessor;
        setParameterValue (bothProcessor, ParamIDs::polarity, 3.0f); // Invert both
        prepare (bothProcessor);

        auto bothBuffer = reference;
        processAll (bothProcessor, bothBuffer);

        check (isDelayedCopy (bothBuffer, reference, fixedLatency, -1.0f),
               "invert both flips the whole output");
    }

    //==========================================================================
    // The correlation readout is what the auto-align and the user look at.
    {
        const auto correlationFor = [] (float polarity, float delayMs)
        {
            MyFirstStereoAlignerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::polarity, polarity);
            setParameterValue (processor, ParamIDs::delay, delayMs);
            setParameterValue (processor, ParamIDs::channel, 0.0f);
            prepare (processor);

            juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.6));
            fillWithSine (buffer, 100.0, sampleRate);
            buffer.copyFrom (1, 0, buffer, 0, 0, buffer.getNumSamples());

            processAll (processor, buffer);

            return processor.getCorrelation();
        };

        const auto identical = correlationFor (0.0f, 0.0f);
        const auto inverted  = correlationFor (1.0f, 0.0f);
        const auto quadrature = correlationFor (0.0f, 2.5f); // 90 deg at 100 Hz

        check (identical > 0.99f, "identical channels read +1.00");
        check (inverted < -0.99f, "one inverted channel reads -1.00");
        check (std::abs (quadrature) < 0.05f, "a 90 degree offset reads 0.00");
    }

    //==========================================================================
    // Auto-align measures a late right channel and delays the left one.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        fillCorrelatedNoise (buffer, 48);
        processAll (processor, buffer);

        check (processor.performAutoAlign(), "auto-align finds a correlation peak");

        auto& apvts = processor.getValueTreeState();
        auto* channel = apvts.getParameter (ParamIDs::channel);
        auto* delay = apvts.getParameter (ParamIDs::delay);

        const auto channelIndex = (int) std::lround (channel->convertFrom0to1 (channel->getValue()));
        const auto delayMs = delay->convertFrom0to1 (delay->getValue());

        check (channelIndex == 1, "a late right channel makes auto-align delay the left one");
        check (std::abs (delayMs - 1.0f) < 0.05f, "48 samples are reported as 1.00 ms");

        // With that setting, an impulse 48 samples later on the right has to
        // come out at the same time as the left one.
        prepare (processor);

        auto impulse = makeImpulse (2, 2200, 0, 48);
        processAll (processor, impulse);

        check (peakIndex (impulse, 0) == peakIndex (impulse, 1),
               "after auto-align the two channels line up");
        check (peakIndex (impulse, 0) == fixedLatency + 48,
               "the aligned pair keeps the lookahead plus the measured offset");
    }

    //==========================================================================
    // Auto-align handles the opposite polarity of offset too.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
        fillCorrelatedNoise (buffer, -32); // right channel arrives early
        processAll (processor, buffer);

        check (processor.performAutoAlign(), "auto-align works with an early right channel");

        auto& apvts = processor.getValueTreeState();
        auto* channel = apvts.getParameter (ParamIDs::channel);
        auto* delay = apvts.getParameter (ParamIDs::delay);

        const auto channelIndex = (int) std::lround (channel->convertFrom0to1 (channel->getValue()));
        const auto delayMs = delay->convertFrom0to1 (delay->getValue());

        check (channelIndex == 0, "an early right channel is delayed instead of the left");
        check (std::abs (delayMs - 32.0f / 48.0f) < 0.03f,
               "32 samples are reported as 0.67 ms");
    }

    //==========================================================================
    // Not enough audio to measure is reported, not guessed.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        prepare (processor);

        check (! processor.performAutoAlign(),
               "auto-align refuses to run before any audio arrived");
    }

    //==========================================================================
    // Both bypass routes pass the delayed input through, polarity and extra
    // delay included, so the crossfade stays time-aligned.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 2.0f);
        setParameterValue (processor, ParamIDs::polarity, 1.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 2000);
        fillWithSine (buffer, 330.0, sampleRate);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (isDelayedCopy (buffer, reference, fixedLatency),
               "the bypass parameter passes the delayed input through");

        MyFirstStereoAlignerAudioProcessor hostProcessor;
        setParameterValue (hostProcessor, ParamIDs::delay, 2.0f);
        setParameterValue (hostProcessor, ParamIDs::polarity, 1.0f);
        setParameterValue (hostProcessor, ParamIDs::bypass, 1.0f);
        prepare (hostProcessor);

        auto hostBuffer = reference;
        processAll (hostProcessor, hostBuffer, true);
        check (isDelayedCopy (hostBuffer, reference, fixedLatency),
               "the host bypass passes the delayed input through");
    }

    //==========================================================================
    // A mono layout has nothing to align: it is only delayed by the lookahead.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeImpulse (1, 2200, 0, 0);
        processAll (processor, buffer);

        check (peakIndex (buffer, 0) == fixedLatency,
               "a mono buffer is delayed by the lookahead only");
        check (! processor.performAutoAlign(),
               "auto-align declines a mono input");
    }

    //==========================================================================
    // Silence stays silent and extreme settings stay finite.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 20.0f);
        setParameterValue (processor, ParamIDs::polarity, 3.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();
        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");

        auto buffer = makeImpulse (2, (int) (sampleRate * 0.5), 0, 0);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::delay,
                               block % 2 == 0 ? 0.0f : 20.0f);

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

        check (finite && peak < 2.0f, "sweeping the delay stays finite and bounded");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstStereoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::delay, 7.25f);
        setParameterValue (processor, ParamIDs::channel, 1.0f);
        setParameterValue (processor, ParamIDs::polarity, 2.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstStereoAlignerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();
        auto* delay = apvts.getParameter (ParamIDs::delay);
        auto* channel = apvts.getParameter (ParamIDs::channel);
        auto* polarity = apvts.getParameter (ParamIDs::polarity);

        check (std::abs (delay->convertFrom0to1 (delay->getValue()) - 7.25f) < 0.02f,
               "the delay survives a state round-trip");
        check (std::abs (channel->convertFrom0to1 (channel->getValue()) - 1.0f) < 0.01f,
               "the delay channel survives a state round-trip");
        check (std::abs (polarity->convertFrom0to1 (polarity->getValue()) - 2.0f) < 0.01f,
               "the polarity survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstStereoAlignerAudioProcessor processor;

        for (const auto* id : { ParamIDs::delay, ParamIDs::channel, ParamIDs::polarity })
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
        MyFirstStereoAlignerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstStereoAlignerAudioProcessorEditor> editor (
            static_cast<MyFirstStereoAlignerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 340);

            auto* delaySlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("delaySlider"));
            auto* channelBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("channelBox"));
            auto* polarityBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("polarityBox"));
            auto* autoAlignButton = dynamic_cast<juce::TextButton*> (editor->findChildWithID ("autoAlignButton"));

            check (delaySlider != nullptr && channelBox != nullptr
                       && polarityBox != nullptr && autoAlignButton != nullptr,
                   "the delay knob, both menus and the auto-align button are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 340,
                   "560x340 is the smallest size the layout allows");

            if (delaySlider != nullptr && channelBox != nullptr && polarityBox != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::delay, 3.5f);
                setParameterValue (editorProcessor, ParamIDs::channel, 1.0f);

                check (std::abs (delaySlider->getValue() - 3.5) < 0.05,
                       "the delay parameter reaches its knob");
                check (channelBox->getSelectedItemIndex() == 1,
                       "the delay channel reaches its menu");

                check (! delaySlider->getBounds().intersects (channelBox->getBounds()),
                       "the knob and the menus do not overlap at the minimum size");
                check (! channelBox->getBounds().intersects (polarityBox->getBounds()),
                       "the two menus do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
