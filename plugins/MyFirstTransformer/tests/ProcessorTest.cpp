// Headless driver: runs the real AudioProcessor through processBlock() without
// a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTransformerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTransformerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTransformerAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);
            const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * (float) std::sin (increment * (double) (i + channel));
        }

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (length * buffer.getNumChannels()));
    }

    double mean (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
                sum += (double) buffer.getSample (channel, start + i);

        return sum / (double) (length * buffer.getNumChannels());
    }

    // Amplitude of one bin, using a whole number of periods to keep leakage
    // from inflating the harmonic ratios.
    double magnitudeAt (const juce::AudioBuffer<float>& buffer, double frequency,
                        int start, int length)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto cosine = 2.0 * std::cos (omega);
        const auto* samples = buffer.getReadPointer (0);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto s0 = (double) samples[start + i] + cosine * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto real = s1 - s2 * std::cos (omega);
        const auto imaginary = s2 * std::sin (omega);

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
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

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    bool matchesExactly (const juce::AudioBuffer<float>& actual,
                         const juce::AudioBuffer<float>& reference)
    {
        for (int channel = 0; channel < actual.getNumChannels(); ++channel)
            for (int i = 0; i < actual.getNumSamples(); ++i)
                if (std::abs (actual.getSample (channel, i) - reference.getSample (channel, i)) > 0.0f)
                    return false;

        return true;
    }

    struct Settings
    {
        float drive     = 0.0f;
        float character = 0.0f;
        float weight    = 0.0f;
        float damping   = 0.0f;
        float mix       = 100.0f;
        float output    = 0.0f;
    };

    void applySettings (MyFirstTransformerAudioProcessor& processor, const Settings& settings)
    {
        setParameterValue (processor, ParamIDs::drive,     settings.drive);
        setParameterValue (processor, ParamIDs::character, settings.character);
        setParameterValue (processor, ParamIDs::weight,    settings.weight);
        setParameterValue (processor, ParamIDs::damping,   settings.damping);
        setParameterValue (processor, ParamIDs::mix,       settings.mix);
        setParameterValue (processor, ParamIDs::output,    settings.output);
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        MyFirstTransformerAudioProcessor processor;
        Settings settings;

        applySettings (processor, settings);
        prepare (processor);

        check (processor.getLatencySamples() == 0,
               "the colouration chain reports no latency for the host to compensate");
    }

    //--------------------------------------------------------------------------
    {
        // Mix at zero is a bit-exact bypass of the whole colouration path.
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.drive = 18.0f;
        settings.character = 100.0f;
        settings.weight = 9.0f;
        settings.damping = 80.0f;
        settings.mix = 0.0f;

        applySettings (processor, settings);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.25, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (matchesExactly (buffer, reference),
               "mix at 0 % passes the input through bit-exactly");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.drive = 12.0f;
        settings.character = 60.0f;
        settings.weight = 6.0f;

        applySettings (processor, settings);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.25, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer, true);

        check (matchesExactly (buffer, reference),
               "host bypass passes the input through bit-exactly");
    }

    //--------------------------------------------------------------------------
    {
        // With drive at 0 dB and Character at 0 % the curve is tanh(x), which is
        // unity for the small signals the test uses.
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.damping = 0.0f;

        applySettings (processor, settings);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.001f);
        const auto inputRms = rms (buffer, 0, buffer.getNumSamples());
        processAll (processor, buffer);
        const auto outputRms = rms (buffer, (int) (sampleRate * 0.1),
                                   (int) (sampleRate * 0.3));

        check (std::abs (outputRms / inputRms - 1.0) < 0.01,
               "small signals come out at unity gain when the curve is undriven");
    }

    //--------------------------------------------------------------------------
    {
        // Character moves the curve from symmetric (odd harmonics only) to
        // biased (a strong second harmonic).
        auto secondHarmonicRatio = [] (float character, double& thirdRatio)
        {
            MyFirstTransformerAudioProcessor processor;
            Settings settings;
            settings.drive = 12.0f;
            settings.character = character;
            settings.damping = 0.0f;

            applySettings (processor, settings);
            prepare (processor);

            auto buffer = makeSine (200.0, 0.6, 0.5f);
            processAll (processor, buffer);

            const auto start = (int) (sampleRate * 0.2);
            const auto length = 4800;   // 20 periods of 200 Hz

            const auto fundamental = magnitudeAt (buffer, 200.0, start, length);
            const auto second = magnitudeAt (buffer, 400.0, start, length);
            thirdRatio = magnitudeAt (buffer, 600.0, start, length) / fundamental;

            return second / fundamental;
        };

        double oddThirdRatio = 0.0;
        double evenThirdRatio = 0.0;

        const auto symmetricSecond = secondHarmonicRatio (0.0f, oddThirdRatio);
        const auto biasedSecond = secondHarmonicRatio (100.0f, evenThirdRatio);

        check (oddThirdRatio > 0.02,
               "driving the symmetric curve adds odd harmonics");
        check (symmetricSecond < 0.005,
               "the symmetric curve barely produces a second harmonic");
        check (biasedSecond > 0.02,
               "Character biases the curve and adds a second harmonic");
        check (biasedSecond > symmetricSecond * 10.0,
               "Character is the control that decides how much even harmonic appears");
        check (evenThirdRatio > 0.01,
               "the biased curve still has the odd harmonics of the core");
    }

    //--------------------------------------------------------------------------
    {
        auto rmsWithWeight = [] (float weightDb)
        {
            MyFirstTransformerAudioProcessor processor;
            Settings settings;
            settings.weight = weightDb;
            settings.damping = 0.0f;

            applySettings (processor, settings);
            prepare (processor);

            auto buffer = makeSine (40.0, 1.0, 0.2f);
            processAll (processor, buffer);

            return rms (buffer, (int) (sampleRate * 0.5), (int) (sampleRate * 0.4));
        };

        const auto flat = rmsWithWeight (0.0f);
        const auto weighted = rmsWithWeight (9.0f);

        check (weighted / flat > 1.8,
               "Weight lifts the 45 Hz core resonance");
    }

    //--------------------------------------------------------------------------
    {
        auto rmsWithDamping = [] (float dampingPercent)
        {
            MyFirstTransformerAudioProcessor processor;
            Settings settings;
            settings.damping = dampingPercent;

            applySettings (processor, settings);
            prepare (processor);

            auto buffer = makeSine (9000.0, 0.5, 0.2f);
            processAll (processor, buffer);

            return rms (buffer, (int) (sampleRate * 0.2), (int) (sampleRate * 0.25));
        };

        const auto wide = rmsWithDamping (0.0f);
        const auto damped = rmsWithDamping (100.0f);

        check (damped / wide < 0.5,
               "Damping rolls the top off like leakage inductance");
    }

    //--------------------------------------------------------------------------
    {
        // The biased curve rectifies the signal; the DC blocker must take that
        // offset back out, otherwise the mix would shift the whole track.
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.drive = 12.0f;
        settings.character = 100.0f;

        applySettings (processor, settings);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        buffer.clear();

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, 0.5f);

        processAll (processor, buffer);

        const auto offset = mean (buffer, (int) (sampleRate * 0.25), (int) (sampleRate * 0.2));

        check (std::abs (offset) < 0.005,
               "the DC blocker removes the offset the asymmetric curve creates");
        check (isFinite (buffer), "a constant input stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // Everything at once, well past what the defaults ask for: the output
        // must stay bounded and finite.
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.drive = 24.0f;
        settings.character = 100.0f;
        settings.weight = 12.0f;
        settings.damping = 100.0f;
        settings.output = 12.0f;

        applySettings (processor, settings);
        prepare (processor);

        auto buffer = makeSine (120.0, 0.5, 0.95f);
        processAll (processor, buffer);

        check (isFinite (buffer), "extreme settings stay finite");
        check (peakMagnitude (buffer) < 20.0f,
               "extreme settings keep the output bounded");
    }

    //--------------------------------------------------------------------------
    {
        // Mono sessions must work too: the processor must not read a second
        // channel that is not there.
        MyFirstTransformerAudioProcessor processor;
        Settings settings;
        settings.drive = 12.0f;
        settings.character = 50.0f;
        settings.weight = 6.0f;

        applySettings (processor, settings);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4096);
        fillWithSine (buffer, 330.0, sampleRate);
        processAll (processor, buffer);

        check (isFinite (buffer), "a mono layout processes without reading past the buffer");
        check (peakMagnitude (buffer) > 0.1f, "a mono layout still produces signal");
    }

    //--------------------------------------------------------------------------
    std::printf ("\n%d failure(s)\n", failureCount());
    return failureCount() == 0 ? 0 : 1;
}
