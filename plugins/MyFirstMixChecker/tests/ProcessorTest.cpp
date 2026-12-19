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
    constexpr int totalSamples = (int) sampleRate;

    // Smoothing and the profile crossfade are 20 ms, so the measurements start
    // well after any switch has settled.
    constexpr int steadyStart = (int) (sampleRate * 0.3);
    constexpr int steadyLength = (int) (sampleRate * 0.6);

    void setParameterValue (MyFirstMixCheckerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMixCheckerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMixCheckerAudioProcessor& processor,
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

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel,
                  int start, int length)
    {
        const auto* samples = buffer.getReadPointer (channel);
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
            sum += (double) samples[start + i] * (double) samples[start + i];

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length));
    }

    double sideRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        const auto* left = buffer.getReadPointer (0);
        const auto* right = buffer.getReadPointer (1);
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto side = 0.5 * ((double) left[start + i] - (double) right[start + i]);
            sum += side * side;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length));
    }

    double midRmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        const auto* left = buffer.getReadPointer (0);
        const auto* right = buffer.getReadPointer (1);
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto mid = 0.5 * ((double) left[start + i] + (double) right[start + i]);
            sum += mid * mid;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length));
    }

    juce::AudioBuffer<float> makeStereoSine (double frequency, double amplitude,
                                             double phaseOffset)
    {
        juce::AudioBuffer<float> buffer (2, totalSamples);

        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int i = 0; i < totalSamples; ++i)
        {
            buffer.setSample (0, i, (float) (amplitude * std::sin (increment * i)));
            buffer.setSample (1, i, (float) (amplitude * std::sin (increment * i + phaseOffset)));
        }

        return buffer;
    }

    juce::AudioBuffer<float> makeLeftOnlySine (double frequency, double amplitude)
    {
        juce::AudioBuffer<float> buffer (2, totalSamples);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int i = 0; i < totalSamples; ++i)
            buffer.setSample (0, i, (float) (amplitude * std::sin (increment * i)));

        return buffer;
    }

    double levelDelta (int profile, double frequency)
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::profile, (float) profile);
        prepare (processor);

        auto buffer = makeStereoSine (frequency, 0.5, 0.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        return rmsDb (buffer, 0, steadyStart, steadyLength)
               - rmsDb (reference, 0, steadyStart, steadyLength);
    }

    void setMonoInvert (MyFirstMixCheckerAudioProcessor& processor, int mono, int invert)
    {
        setParameterValue (processor, ParamIDs::mono, (float) mono);
        setParameterValue (processor, ParamIDs::invert, (float) invert);
    }
}

//==============================================================================
int main()
{
    //==========================================================================
    // Default settings have to be an exact pass-through: the profile is
    // "Full range", width is 100 % and trim is 0 dB.
    {
        MyFirstMixCheckerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeStereoSine (440.0, 0.5, 0.7);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "default settings leave the signal bit-exact");
    }

    //==========================================================================
    // Width 0 folds the side signal away and keeps the mid level.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeStereoSine (440.0, 0.4, 1.1);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto midBefore = midRmsDb (reference, steadyStart, steadyLength);
        const auto midAfter  = midRmsDb (buffer, steadyStart, steadyLength);

        check (std::abs (midAfter - midBefore) < 0.1,
               "width 0 keeps the mid level");
        check (sideRmsDb (buffer, steadyStart, steadyLength) < -80.0,
               "width 0 removes the side signal");

        bool channelsEqual = true;

        for (int i = steadyStart; i < steadyStart + steadyLength; ++i)
            channelsEqual = channelsEqual
                            && std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) < 1.0e-7f;

        check (channelsEqual, "width 0 makes both channels identical");
    }

    //==========================================================================
    // Width 200 % doubles the side signal.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 200.0f);
        prepare (processor);

        auto buffer = makeStereoSine (440.0, 0.4, 1.1);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto delta = sideRmsDb (buffer, steadyStart, steadyLength)
                           - sideRmsDb (reference, steadyStart, steadyLength);

        check (std::abs (delta - 6.02) < 0.15,
               "width 200 adds 6 dB of side signal");
    }

    //==========================================================================
    // Mono folds a one-sided signal into both channels and nulls an
    // out-of-phase one.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setMonoInvert (processor, 1, 0);
        prepare (processor);

        auto buffer = makeLeftOnlySine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto delta = rmsDb (buffer, 0, steadyStart, steadyLength)
                           - rmsDb (reference, 0, steadyStart, steadyLength);

        std::fprintf (stderr, "DEBUG mono delta=%.4f out=%.4f ref=%.4f\n",
                      (double) delta,
                      rmsDb (buffer, 0, steadyStart, steadyLength),
                      rmsDb (reference, 0, steadyStart, steadyLength));
        for (int k = 0; k < 4; ++k)
        {
            const auto i = steadyStart + k * 5000;
            std::fprintf (stderr, "DEBUG probe %d out=%.8f ref=%.8f ratio=%.6f\n",
                          i, (double) buffer.getSample (0, i),
                          (double) reference.getSample (0, i),
                          (double) (buffer.getSample (0, i) / reference.getSample (0, i)));
        }
        check (std::abs (delta + 6.02) < 0.1,
               "mono drops a left-only signal by 6 dB on both channels");

        bool channelsEqual = true;

        for (int i = steadyStart; i < steadyStart + steadyLength; ++i)
            channelsEqual = channelsEqual
                            && std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) < 1.0e-7f;

        check (channelsEqual, "mono makes both channels identical");

        auto outOfPhase = makeStereoSine (1000.0, 0.5, juce::MathConstants<double>::pi);
        processAll (processor, outOfPhase);

        check (rmsDb (outOfPhase, 0, steadyStart, steadyLength) < -70.0,
               "mono cancels out-of-phase content");
    }

    //==========================================================================
    // Speaker profiles reject what the real thing cannot reproduce and pass
    // the midrange.
    {
        check (levelDelta (2, 60.0) < -25.0, "the phone profile rejects 60 Hz");
        check (levelDelta (2, 12000.0) < -18.0, "the phone profile rejects 12 kHz");
        check (std::abs (levelDelta (2, 1000.0)) < 1.0,
               "the phone profile passes 1 kHz within 1 dB");

        check (levelDelta (1, 30.0) < -20.0, "the laptop profile rejects 30 Hz");
        check (std::abs (levelDelta (1, 1000.0)) < 0.5,
               "the laptop profile passes 1 kHz within 0.5 dB");

        check (levelDelta (3, 60.0) < -6.0, "the Auratone profile rejects 60 Hz");
        check (std::abs (levelDelta (3, 1000.0)) < 0.5,
               "the Auratone profile passes 1 kHz within 0.5 dB");

        check (levelDelta (4, 60.0) > 1.5, "the club profile boosts the low end");
        check (std::abs (levelDelta (4, 1000.0)) < 0.5,
               "the club profile passes 1 kHz within 0.5 dB");
    }

    //==========================================================================
    // Trim is exact and the polarity switch inverts.
    {
        const auto trimDelta = [] (float trim)
        {
            MyFirstMixCheckerAudioProcessor processor;
            setParameterValue (processor, ParamIDs::trim, trim);
            prepare (processor);

            auto buffer = makeStereoSine (1000.0, 0.4, 0.0);
            const auto reference = buffer;

            processAll (processor, buffer);

            return rmsDb (buffer, 0, steadyStart, steadyLength)
                   - rmsDb (reference, 0, steadyStart, steadyLength);
        };

        check (std::abs (trimDelta (-6.0f) + 6.0f) < 0.05, "trim -6 dB removes 6 dB");
        check (std::abs (trimDelta (12.0f) - 12.0f) < 0.05, "trim +12 dB adds 12 dB");

        MyFirstMixCheckerAudioProcessor processor;
        setMonoInvert (processor, 0, 1);
        prepare (processor);

        auto buffer = makeStereoSine (700.0, 0.5, 0.4);
        const auto reference = buffer;

        processAll (processor, buffer);

        bool inverted = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = steadyStart; i < steadyStart + steadyLength; ++i)
                inverted = inverted
                           && std::abs (buffer.getSample (channel, i)
                                        + reference.getSample (channel, i)) < 1.0e-6f;

        check (inverted, "invert flips the polarity of both channels");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::profile, 2.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        setParameterValue (processor, ParamIDs::mono, 1.0f);
        setParameterValue (processor, ParamIDs::trim, -12.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeStereoSine (440.0, 0.5, 0.6);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference),
               "the bypass parameter passes the signal through");

        auto hostBuffer = makeStereoSine (440.0, 0.5, 0.6);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "the host bypass passes the signal through");
    }

    //==========================================================================
    // Rapid profile switching while audio plays must stay bounded.
    {
        MyFirstMixCheckerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeStereoSine (220.0, 0.5, 0.9);
        bool finite = true;
        float peak = 0.0f;

        for (int block = 0; block < 40; ++block)
        {
            setParameterValue (processor, ParamIDs::profile, (float) (block % 6));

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

        check (finite && peak < 4.0f, "profile switching stays finite and bounded");
    }

    //==========================================================================
    // Silence in, silence out.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::profile, 4.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, totalSamples);
        silence.clear();

        processAll (processor, silence);

        bool allZero = true;

        for (int channel = 0; channel < silence.getNumChannels(); ++channel)
            for (int i = 0; i < silence.getNumSamples(); ++i)
                allZero = allZero && std::abs (silence.getSample (channel, i)) < 1.0e-12f;

        check (allZero, "silence in produces silence out");
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstMixCheckerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::profile, 2.0f);
        setParameterValue (processor, ParamIDs::width, 40.0f);
        setMonoInvert (processor, 1, 1);
        setParameterValue (processor, ParamIDs::trim, -3.0f);

        prepare (processor);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMixCheckerAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        const auto valueOf = [&apvts] (const char* id)
        {
            auto* parameter = apvts.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::profile) - 2.0f) < 0.01f,
               "the profile survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::width) - 40.0f) < 0.1f,
               "the width survives a state round-trip");
        check (valueOf (ParamIDs::mono) > 0.5f, "the mono switch survives a state round-trip");
        check (valueOf (ParamIDs::invert) > 0.5f, "the invert switch survives a state round-trip");
        check (std::abs (valueOf (ParamIDs::trim) + 3.0f) < 0.1f,
               "the trim survives a state round-trip");
    }

    //==========================================================================
    // Value -> text -> value -> text has to settle, which is what the CLAP
    // validator checks.
    {
        MyFirstMixCheckerAudioProcessor processor;

        for (const auto* id : { ParamIDs::profile, ParamIDs::width, ParamIDs::mono,
                                ParamIDs::invert, ParamIDs::trim })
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
        MyFirstMixCheckerAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstMixCheckerAudioProcessorEditor> editor (
            static_cast<MyFirstMixCheckerAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (560, 340);

            auto* profileBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("profileBox"));
            auto* widthSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("widthSlider"));
            auto* trimSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("trimSlider"));
            auto* monoButton = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("monoButton"));
            auto* invertButton = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("invertButton"));
            auto* bypassButton = dynamic_cast<juce::ToggleButton*> (editor->findChildWithID ("bypassButton"));

            check (profileBox != nullptr && widthSlider != nullptr && trimSlider != nullptr
                       && monoButton != nullptr && invertButton != nullptr
                       && bypassButton != nullptr,
                   "the profile menu, both knobs and all three switches are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 560
                       && constrainer->getMinimumHeight() == 340,
                   "560x340 is the smallest size the layout allows");

            if (profileBox != nullptr && widthSlider != nullptr && trimSlider != nullptr
                && monoButton != nullptr && invertButton != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::profile, 3.0f);
                setParameterValue (editorProcessor, ParamIDs::width, 70.0f);
                setParameterValue (editorProcessor, ParamIDs::trim, -5.0f);
                setMonoInvert (editorProcessor, 1, 1);

                check (profileBox->getSelectedItemIndex() == 3,
                       "the profile parameter reaches its menu");
                check (std::abs (widthSlider->getValue() - 70.0) < 0.1,
                       "the width parameter reaches its knob");
                check (std::abs (trimSlider->getValue() + 5.0) < 0.1,
                       "the trim parameter reaches its knob");
                check (monoButton->getToggleState() && invertButton->getToggleState(),
                       "the switches follow their parameters");

                check (! widthSlider->getBounds().intersects (trimSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
                check (! monoButton->getBounds().intersects (invertButton->getBounds()),
                       "the switches do not overlap at the minimum size");
                check (! profileBox->getBounds().intersects (widthSlider->getBounds()),
                       "the profile menu does not overlap the knobs");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
