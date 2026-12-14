#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>

namespace
{
    using AP = MyFirstKaraokeAudioProcessor;

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr float amplitude = 0.5f;
    constexpr float sineRms = 0.35355339f;

    void setFloat (AP& processor, const char* id, float value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void setChoice (AP& processor, const char* id, int index)
    {
        processor.getValueTreeState().getParameter (id)
            ->setValueNotifyingHost (index == 0 ? 0.0f : 1.0f);
    }

    void setBool (AP& processor, const char* id, bool value)
    {
        processor.getValueTreeState().getParameter (id)
            ->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    bool prepareStereo (AP& processor, double rate = sampleRate, int size = blockSize)
    {
        const auto accepted = processor.setBusesLayout (
            waives::test::makeLayout (juce::AudioChannelSet::stereo(),
                                      juce::AudioChannelSet::stereo()));
        processor.prepareToPlay (rate, size);
        return accepted;
    }

    // Continuous phase across blocks, so the filter sees a steady tone.
    void fillSine (juce::AudioBuffer<float>& buffer, double& phase, double increment,
                   float rightScale, float level = amplitude)
    {
        const auto twoPi = juce::MathConstants<double>::twoPi;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto value = level * (float) std::sin (phase);
            phase += increment;

            if (phase >= twoPi)
                phase -= twoPi;

            buffer.setSample (0, i, value);

            for (int channel = 1; channel < buffer.getNumChannels(); ++channel)
                buffer.setSample (channel, i, rightScale * value);
        }
    }

    struct Level
    {
        float left;
        float right;
    };

    /** rightScale 1 is centre-panned, -1 is side-only, 0.5 is a mid/side mix. */
    Level runSine (AP& processor, int blocks, double frequency, float rightScale = 1.0f,
                   float level = amplitude)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        double phase = 0.0;
        const auto increment = juce::MathConstants<double>::twoPi * frequency / sampleRate;

        for (int block = 0; block < blocks; ++block)
        {
            fillSine (buffer, phase, increment, rightScale, level);
            processor.processBlock (buffer, midi);
        }

        return { buffer.getRMSLevel (0, 0, blockSize), buffer.getRMSLevel (1, 0, blockSize) };
    }

    void fillDeterministic (juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = 0.4f * std::sin (0.037f * (float) (i + 13 * channel))
                             + 0.1f * std::sin (0.011f * (float) (i + 5 * channel));
        }
    }
}

int main()
{
    using waives::test::check;

    // -----------------------------------------------------------------------
    // Bus layout and latency
    // -----------------------------------------------------------------------
    {
        AP processor;

        check (processor.setBusesLayout (waives::test::makeLayout (
                   juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo layout is accepted");
        check (processor.setBusesLayout (waives::test::makeLayout (
                   juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono layout is accepted");
        check (! processor.setBusesLayout (waives::test::makeLayout (
                   juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "a stereo to mono layout is rejected");

        processor.prepareToPlay (sampleRate, blockSize);
        check (processor.getLatencySamples() == 0, "reports zero latency");
        check (processor.getTailLengthSeconds() <= 0.0, "reports no tail");
    }

    // -----------------------------------------------------------------------
    // Parameters
    // -----------------------------------------------------------------------
    {
        AP processor;

        for (auto* id : { "mode", "center", "lowCut", "highCut", "width", "output", "bypass" })
        {
            const juce::String message = juce::String ("parameter '") + id + "' exists";
            check (processor.getValueTreeState().getParameter (id) != nullptr,
                   message.toRawUTF8());
        }

        check (processor.getName() == "MyFirstKaraoke", "plugin reports its name");
    }

    // -----------------------------------------------------------------------
    // Unity setting and bypass are bit-exact
    // -----------------------------------------------------------------------
    {
        AP processor;
        setFloat (processor, "center", 0.0f);
        setFloat (processor, "width", 100.0f);
        setFloat (processor, "output", 0.0f);
        prepareStereo (processor);

        juce::AudioBuffer<float> input (2, blockSize);
        fillDeterministic (input);
        auto output = input;

        juce::MidiBuffer midi;
        processor.processBlock (output, midi);

        check (waives::test::buffersMatch (input, output),
               "centre 0 %, width 100 %, output 0 dB is bit-exact");
    }

    {
        AP processor;
        prepareStereo (processor);

        juce::AudioBuffer<float> settle (2, blockSize);
        juce::MidiBuffer midi;

        for (int block = 0; block < 10; ++block)
        {
            settle.clear();
            processor.processBlockBypassed (settle, midi);
        }

        juce::AudioBuffer<float> input (2, blockSize);
        fillDeterministic (input);
        auto output = input;
        processor.processBlockBypassed (output, midi);

        check (waives::test::buffersMatch (input, output),
               "host bypass is bit-exact once the crossfade has settled");
    }

    {
        AP processor;
        setBool (processor, "bypass", true);
        prepareStereo (processor);

        juce::AudioBuffer<float> input (2, blockSize);
        fillDeterministic (input);
        auto output = input;

        juce::MidiBuffer midi;
        processor.processBlock (output, midi);

        check (waives::test::buffersMatch (input, output),
               "the bypass parameter is bit-exact");
    }

    // -----------------------------------------------------------------------
    // Centre removal
    // -----------------------------------------------------------------------
    {
        AP processor;
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0);
        check (level.left < 0.05f && level.right < 0.05f,
               "a centre-panned 1 kHz tone is removed at the default setting");
    }

    {
        AP processor;
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0, -1.0f);
        check (std::abs (level.left - sineRms) < 0.004f
                   && std::abs (level.right - sineRms) < 0.004f,
               "side-only content passes untouched at the default setting");
    }

    {
        AP processor;
        setFloat (processor, "center", 50.0f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0);
        check (level.left > 0.10f && level.left < 0.25f,
               "50 % centre leaves about half of the centre tone");
    }

    // -----------------------------------------------------------------------
    // Centre isolation
    // -----------------------------------------------------------------------
    {
        AP processor;
        setChoice (processor, "mode", 1);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0);
        check (std::abs (level.left - sineRms) < 0.01f && std::abs (level.right - sineRms) < 0.01f,
               "isolate centre keeps a centre-panned tone");
        check (std::abs (level.left - level.right) < 1.0e-5f,
               "isolate centre outputs the same signal on both channels");
    }

    {
        AP processor;
        setChoice (processor, "mode", 1);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0, -1.0f);
        check (level.left < 0.01f && level.right < 0.01f,
               "isolate centre rejects side-only content");
    }

    // -----------------------------------------------------------------------
    // Band limits
    // -----------------------------------------------------------------------
    {
        AP processor;
        setFloat (processor, "lowCut", 300.0f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 60.0);
        check (level.left > 0.30f, "a 60 Hz centre tone survives a 300 Hz low cut");
    }

    {
        AP processor;
        setFloat (processor, "lowCut", 300.0f);
        setFloat (processor, "highCut", 3000.0f);
        prepareStereo (processor);

        // The band edges have opposite phase slopes, so the subtraction is
        // deepest near their geometric centre (sqrt (300 * 3000) ~ 950 Hz).
        const auto level = runSine (processor, 40, 950.0);
        check (level.left < 0.05f, "a tone at the band centre is still removed inside the band");
    }

    {
        AP processor;
        setFloat (processor, "highCut", 2000.0f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 10000.0);
        check (level.left > 0.30f, "a 10 kHz centre tone survives a 2 kHz high cut");
    }

    // -----------------------------------------------------------------------
    // Width and output trim
    // -----------------------------------------------------------------------
    {
        AP processor;
        setFloat (processor, "center", 0.0f);
        setFloat (processor, "width", 0.0f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0, 0.5f);
        check (std::abs (level.left - level.right) < 1.0e-5f,
               "width 0 % collapses the output to mono");
        check (std::abs (level.left - 0.75f * sineRms) < 0.01f,
               "width 0 % keeps the mid level");
    }

    {
        AP processor;
        setFloat (processor, "center", 0.0f);
        setFloat (processor, "width", 200.0f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0, 0.5f);
        check (std::abs (level.left - 1.25f * sineRms) < 0.01f,
               "width 200 % doubles the side signal");
        check (std::abs (level.right - 0.25f * sineRms) < 0.01f,
               "width 200 % scales the opposite side down");
    }

    {
        AP processor;
        setFloat (processor, "center", 0.0f);
        setFloat (processor, "output", -6.0206f);
        prepareStereo (processor);

        const auto level = runSine (processor, 40, 1000.0);
        check (std::abs (level.left - 0.5f * sineRms) < 0.002f,
               "an output trim of -6 dB halves the level");
    }

    // -----------------------------------------------------------------------
    // Mono, state, long blocks, extremes
    // -----------------------------------------------------------------------
    {
        AP processor;
        setChoice (processor, "mode", 1);

        const auto accepted = processor.setBusesLayout (waives::test::makeLayout (
            juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono()));
        check (accepted, "mono layout prepares for processing");
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (1, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        const auto increment = juce::MathConstants<double>::twoPi * 1000.0 / sampleRate;
        bool finite = true;

        for (int block = 0; block < 8; ++block)
        {
            fillSine (buffer, phase, increment, 1.0f);
            processor.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                finite = finite && std::isfinite (buffer.getSample (0, i));
        }

        check (finite, "mono processing stays finite");
        check (buffer.getRMSLevel (0, 0, blockSize) > 0.3f,
               "mono processing keeps a centre tone in isolate mode");
    }

    {
        AP processor;
        setFloat (processor, "center", 35.0f);
        setFloat (processor, "lowCut", 250.0f);
        setFloat (processor, "highCut", 6000.0f);
        setFloat (processor, "width", 140.0f);
        setFloat (processor, "output", -3.0f);
        setChoice (processor, "mode", 1);
        setBool (processor, "bypass", true);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        AP restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto value = [&restored] (const char* id)
        {
            return restored.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (value ("center") - 35.0f) < 0.05f, "state restores the centre amount");
        check (std::abs (value ("lowCut") - 250.0f) < 0.5f, "state restores the low cut");
        check (std::abs (value ("highCut") - 6000.0f) < 2.0f, "state restores the high cut");
        check (std::abs (value ("width") - 140.0f) < 0.05f, "state restores the width");
        check (std::abs (value ("output") + 3.0f) < 0.05f, "state restores the output trim");
        check (value ("mode") > 0.5f, "state restores the mode");
        check (value ("bypass") > 0.5f, "state restores the bypass");
    }

    {
        AP processor;
        prepareStereo (processor, sampleRate, 64);

        juce::AudioBuffer<float> buffer (2, 1024);
        fillDeterministic (buffer);

        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);

        bool finite = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "a block longer than the prepared size is processed");
    }

    {
        bool stable = true;

        for (int mode = 0; mode < 2; ++mode)
            for (float center : { 0.0f, 100.0f })
                for (float low : { 20.0f, 2000.0f })
                    for (float high : { 1000.0f, 20000.0f })
                    {
                        AP processor;
                        setChoice (processor, "mode", mode);
                        setFloat (processor, "center", center);
                        setFloat (processor, "lowCut", low);
                        setFloat (processor, "highCut", high);
                        setFloat (processor, "width", 200.0f);
                        setFloat (processor, "output", 24.0f);
                        prepareStereo (processor);

                        const auto level = runSine (processor, 8, 1000.0, -0.5f, 0.9f);
                        stable = stable
                                 && std::isfinite (level.left) && std::isfinite (level.right)
                                 && level.left < 100.0f && level.right < 100.0f;
                    }

        check (stable, "every mode and filter extreme stays finite");
    }

    return waives::test::report();
}
