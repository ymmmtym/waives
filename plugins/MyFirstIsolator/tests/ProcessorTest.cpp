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
    constexpr double testSampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstIsolatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstIsolatorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, testSampleRate, blockSize);
        processor.prepareToPlay (testSampleRate, blockSize);
    }

    void processAll (MyFirstIsolatorAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     int start = 0,
                     int length = -1,
                     bool hostBypass = false)
    {
        if (length < 0)
            length = buffer.getNumSamples() - start;

        juce::MidiBuffer midi;

        for (int offset = 0; offset < length; offset += blockSize)
        {
            const auto chunk = juce::jmin (blockSize, length - offset);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start + offset, chunk);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (testSampleRate * seconds));
        fillWithSine (buffer, frequency, testSampleRate);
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

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -200.0);
    }

    // The second half of the buffer: past the crossfade and filter start-up.
    int steadyStart (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }
    int steadyLength (const juce::AudioBuffer<float>& buffer) { return buffer.getNumSamples() / 2; }

    /** Level of a tone after the isolator, relative to the same tone's input. */
    double bandGainDb (MyFirstIsolatorAudioProcessor& processor, double frequency)
    {
        auto buffer = makeSine (frequency, 1.0);

        const auto before = rmsDb (buffer, 0, steadyStart (buffer), steadyLength (buffer));
        processAll (processor, buffer);
        const auto after = rmsDb (buffer, 0, steadyStart (buffer), steadyLength (buffer));

        return after - before;
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }
}

int main()
{
    //==========================================================================
    // Layout and latency.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == 0, "the isolator reports zero latency");
        check (processor.getTotalNumInputChannels() == 2, "the default bus layout is stereo");

        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                             juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                             juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                               juce::AudioChannelSet::stereo())),
               "mono in / stereo out is rejected");

        processor.releaseResources();
    }

    //==========================================================================
    // Unity gain on all three bands rebuilds the input: the Linkwitz-Riley
    // branches sum to an all-pass, so only the phase may differ.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        for (const auto frequency : { 60.0, 1000.0, 10000.0 })
        {
            const auto gain = bandGainDb (processor, frequency);

            check (std::abs (gain) < 0.5,
                   (juce::String ("all bands at 0 dB is flat at ") + juce::String (frequency, 0)
                    + " Hz").toRawUTF8());
        }

        processor.releaseResources();
    }

    //==========================================================================
    // Each kill switch removes its band and leaves the others alone.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowKill, 1.0f);
        check (bandGainDb (processor, 60.0) < -40.0, "low kill removes a 60 Hz tone");
        check (std::abs (bandGainDb (processor, 10000.0)) < 0.5, "low kill leaves a 10 kHz tone alone");

        processor.releaseResources();
    }

    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::highKill, 1.0f);
        check (bandGainDb (processor, 10000.0) < -40.0, "high kill removes a 10 kHz tone");
        check (std::abs (bandGainDb (processor, 60.0)) < 0.5, "high kill leaves a 60 Hz tone alone");

        processor.releaseResources();
    }

    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::midKill, 1.0f);
        // 1 kHz sits near the top of the mid band, where the high band's LR4
        // skirt still leaks about -32 dB into the sum.
        check (bandGainDb (processor, 1000.0) < -25.0, "mid kill removes a 1 kHz tone");
        check (std::abs (bandGainDb (processor, 60.0)) < 1.0, "mid kill leaves a 60 Hz tone alone");
        check (std::abs (bandGainDb (processor, 10000.0)) < 1.0, "mid kill leaves a 10 kHz tone alone");

        processor.releaseResources();
    }

    //==========================================================================
    // The gain knobs and the output trim move the level by the dB they show.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowGain, 12.0f);
        check (std::abs (bandGainDb (processor, 60.0) - 12.0) < 1.0,
               "low gain at +12 dB boosts a 60 Hz tone by 12 dB");

        setParameterValue (processor, ParamIDs::lowGain, -12.0f);
        check (std::abs (bandGainDb (processor, 60.0) + 12.0) < 1.0,
               "low gain at -12 dB cuts a 60 Hz tone by 12 dB");

        setParameterValue (processor, ParamIDs::lowGain, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        check (std::abs (bandGainDb (processor, 1000.0) + 6.0) < 0.5,
               "the output trim at -6 dB cuts the whole sum by 6 dB");

        processor.releaseResources();
    }

    //==========================================================================
    // The bottom of the gain range is a mute, so a knob can do a kill.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowGain, -60.0f);
        check (bandGainDb (processor, 60.0) < -40.0,
               "low gain at the bottom of its range mutes the band");

        processor.releaseResources();
    }

    //==========================================================================
    // Bypass: both the parameter and the host path leave the input untouched.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowKill, 1.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade to dry finish before comparing.
        auto warmup = makeSine (1000.0, 0.1);
        processAll (processor, warmup);

        auto processed = makeSine (1000.0, 0.5);
        const auto reference = processed;
        processAll (processor, processed);
        check (buffersMatch (processed, reference, 1.0e-6f),
               "the bypass parameter is bit-exact once the crossfade settles");

        processor.releaseResources();
    }

    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::highKill, 1.0f);

        // Let the 20 ms crossfade to dry finish before comparing.
        auto warmup = makeSine (10000.0, 0.1);
        processAll (processor, warmup, 0, -1, true);

        auto processed = makeSine (10000.0, 0.5);
        const auto reference = processed;
        processAll (processor, processed, 0, -1, true);
        check (buffersMatch (processed, reference, 1.0e-6f),
               "processBlockBypassed() is bit-exact");

        processor.releaseResources();
    }

    //==========================================================================
    // A kill in the middle of a block ramps, it does not step.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (60.0, 1.0);
        const auto half = buffer.getNumSamples() / 2;

        processAll (processor, buffer, 0, half);
        setParameterValue (processor, ParamIDs::lowKill, 1.0f);
        processAll (processor, buffer, half, buffer.getNumSamples() - half);

        float largestStep = 0.0f;

        for (int i = 1; i < buffer.getNumSamples(); ++i)
            largestStep = juce::jmax (largestStep,
                                      std::abs (buffer.getSample (0, i) - buffer.getSample (0, i - 1)));

        // A 60 Hz tone at 0.5 already moves 0.004 per sample; a hard kill step
        // would jump by the full amplitude.
        check (largestStep < 0.02f, "the kill switch ramps instead of stepping");

        const auto tailStart = buffer.getNumSamples() - buffer.getNumSamples() / 8;
        check (rmsDb (buffer, 0, tailStart, buffer.getNumSamples() - tailStart) < -50.0,
               "the killed band is silent once the ramp is over");

        processor.releaseResources();
    }

    //==========================================================================
    // Stability: silence, a mono buffer and crossovers pushed together.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, 1024);
        silence.clear();
        processAll (processor, silence);
        check (silence.getMagnitude (0, silence.getNumSamples()) == 0.0f,
               "silence in stays silent");

        setParameterValue (processor, ParamIDs::lowCrossover, 1000.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 800.0f);
        setParameterValue (processor, ParamIDs::lowGain, 12.0f);
        setParameterValue (processor, ParamIDs::highGain, 12.0f);

        auto buffer = makeSine (440.0, 0.5);
        processAll (processor, buffer);
        check (allFinite (buffer), "crossovers pushed together stay finite");

        processor.releaseResources();
    }

    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (440.0, 0.5);
        buffer.setSize (1, buffer.getNumSamples(), true, true, true);
        processAll (processor, buffer);

        check (allFinite (buffer) && buffer.getMagnitude (0, buffer.getNumSamples()) > 0.0f,
               "a mono buffer is processed");

        processor.releaseResources();
    }

    //==========================================================================
    // State and text round trips.
    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::lowGain, -7.5f);
        setParameterValue (processor, ParamIDs::midGain, 3.5f);
        setParameterValue (processor, ParamIDs::highGain, -12.0f);
        setParameterValue (processor, ParamIDs::lowKill, 1.0f);
        setParameterValue (processor, ParamIDs::lowCrossover, 180.0f);
        setParameterValue (processor, ParamIDs::highCrossover, 4000.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstIsolatorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::lowGain)->load() + 7.5f) < 0.01f
                   && std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::highGain)->load() + 12.0f) < 0.01f,
               "the band gains survive a state round trip");
        check (restored.getValueTreeState().getRawParameterValue (ParamIDs::lowKill)->load() > 0.5f,
               "a kill switch survives a state round trip");
        check (std::abs (restored.getValueTreeState().getRawParameterValue (ParamIDs::highCrossover)->load() - 4000.0f) < 1.0f,
               "the crossovers survive a state round trip");

        processor.releaseResources();
        restored.releaseResources();
    }

    {
        MyFirstIsolatorAudioProcessor processor;
        prepare (processor);

        bool textRoundTrips = true;

        for (auto* parameter : processor.getParameters())
        {
            const auto text = parameter->getText (parameter->getValue(), 32);
            const auto value = parameter->getValueForText (text);

            if (std::abs (value - parameter->getValue()) > 1.0e-4f)
                textRoundTrips = false;
        }

        check (textRoundTrips, "every parameter's text parses back to its value");

        processor.releaseResources();
    }

    //==========================================================================
    // Editor smoke test: the controls exist, reach their parameters and do not
    // collide at the smallest allowed size.
    {
        MyFirstIsolatorAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstIsolatorAudioProcessorEditor> editor (
            static_cast<MyFirstIsolatorAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (600, 340);

            auto* lowGain = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lowGainSlider"));
            auto* midGain = dynamic_cast<juce::Slider*> (editor->findChildWithID ("midGainSlider"));
            auto* highGain = dynamic_cast<juce::Slider*> (editor->findChildWithID ("highGainSlider"));
            auto* lowCrossover = dynamic_cast<juce::Slider*> (editor->findChildWithID ("lowCrossoverSlider"));
            auto* highCrossover = dynamic_cast<juce::Slider*> (editor->findChildWithID ("highCrossoverSlider"));
            auto* output = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));
            auto* lowKill = dynamic_cast<juce::Button*> (editor->findChildWithID ("lowKillButton"));
            auto* midKill = dynamic_cast<juce::Button*> (editor->findChildWithID ("midKillButton"));
            auto* highKill = dynamic_cast<juce::Button*> (editor->findChildWithID ("highKillButton"));
            auto* bypass = dynamic_cast<juce::Button*> (editor->findChildWithID ("bypassButton"));

            check (lowGain != nullptr && midGain != nullptr && highGain != nullptr
                       && lowCrossover != nullptr && highCrossover != nullptr && output != nullptr,
                   "all six knobs are there");
            check (lowKill != nullptr && midKill != nullptr && highKill != nullptr && bypass != nullptr,
                   "the three kill switches and the bypass are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 600
                       && constrainer->getMinimumHeight() == 340,
                   "600x340 is the smallest size the layout allows");

            if (lowGain != nullptr && highKill != nullptr && lowCrossover != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::midGain, 4.5f);
                setParameterValue (editorProcessor, ParamIDs::highKill, 1.0f);
                setParameterValue (editorProcessor, ParamIDs::lowCrossover, 320.0f);

                check (std::abs (midGain->getValue() - 4.5) < 0.1, "the mid gain reaches its knob");
                check (highKill->getToggleState(), "the high kill reaches its button");
                check (std::abs (lowCrossover->getValue() - 320.0) < 1.0,
                       "the low crossover reaches its knob");

                if (output != nullptr && bypass != nullptr && highCrossover != nullptr)
                    check (! lowGain->getBounds().intersects (output->getBounds())
                               && ! highCrossover->getBounds().intersects (output->getBounds())
                               && ! bypass->getBounds().intersects (highGain->getBounds()),
                           "the controls do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
