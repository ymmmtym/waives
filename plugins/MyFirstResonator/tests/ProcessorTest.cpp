// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstResonatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstResonatorAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstResonatorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeImpulse (double seconds, double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    // Goertzel: the amplitude of one bin, measured from `start` to the end of
    // the buffer. Far cheaper than an FFT and enough to prove which partial the
    // bank is ringing at.
    double toneAmplitude (const juce::AudioBuffer<float>& buffer, int channel,
                          double frequency, double rate, int start, int end = -1)
    {
        if (end < 0)
            end = buffer.getNumSamples();

        const auto length = end - start;

        if (length <= 0)
            return 0.0;

        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / rate;
        const auto coefficient = 2.0 * std::cos (omega);

        double previous = 0.0;
        double beforePrevious = 0.0;

        for (int i = start; i < end; ++i)
        {
            const auto current = (double) buffer.getSample (channel, i)
                                 + coefficient * previous - beforePrevious;
            beforePrevious = previous;
            previous = current;
        }

        const auto real = previous - beforePrevious * std::cos (omega);
        const auto imaginary = beforePrevious * std::sin (omega);

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    double rmsBetween (const juce::AudioBuffer<float>& buffer, int channel,
                       int start, int end)
    {
        start = juce::jmax (0, start);
        end = juce::jmin (buffer.getNumSamples(), end);

        if (end <= start)
            return 0.0;

        double sum = 0.0;

        for (int i = start; i < end; ++i)
            sum += (double) buffer.getSample (channel, i) * (double) buffer.getSample (channel, i);

        return std::sqrt (sum / (double) (end - start));
    }

    juce::AudioBuffer<float> runImpulse (float tune, float decay, float damping,
                                         float brightness, float mix, float output,
                                         double seconds = 1.0)
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, tune);
        setParameterValue (processor, ParamIDs::decay, decay);
        setParameterValue (processor, ParamIDs::damping, damping);
        setParameterValue (processor, ParamIDs::brightness, brightness);
        setParameterValue (processor, ParamIDs::mix, mix);
        setParameterValue (processor, ParamIDs::output, output);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeImpulse (seconds);
        processAll (processor, buffer);

        return buffer;
    }

    juce::AudioBuffer<float> runSine (float tune, float decay, float damping,
                                      float brightness, float mix, float output,
                                      double inputFrequency, double seconds = 2.0,
                                      double rate = sampleRate)
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, tune);
        setParameterValue (processor, ParamIDs::decay, decay);
        setParameterValue (processor, ParamIDs::damping, damping);
        setParameterValue (processor, ParamIDs::brightness, brightness);
        setParameterValue (processor, ParamIDs::mix, mix);
        setParameterValue (processor, ParamIDs::output, output);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor, rate);

        auto buffer = makeSine (inputFrequency, seconds, 0.5f, rate);
        processAll (processor, buffer);

        return buffer;
    }

    float peakBetween (const juce::AudioBuffer<float>& buffer, int channel,
                       int start, int end)
    {
        start = juce::jmax (0, start);
        end = juce::jmin (buffer.getNumSamples(), end);

        float peak = 0.0f;

        for (int i = start; i < end; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }
}

int main()
{
    //==========================================================================
    // Mix at 0 % adds nothing at all.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 220.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (220.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "Mix 0 % is a bit-exact pass-through");
    }

    //==========================================================================
    // A short transient keeps ringing after the input stops.
    {
        const auto processed = runImpulse (220.0f, 600.0f, 0.0f, 50.0f, 100.0f, 0.0f);

        const auto ring = peakBetween (processed, 0, (int) (sampleRate * 0.05),
                                       (int) (sampleRate * 0.15));

        check (ring > 0.002f, "an impulse produces a ring after the transient has passed");
        check (std::isfinite (processed.getSample (0, processed.getNumSamples() - 1)),
               "the resonator output stays finite");
    }

    //==========================================================================
    // The bank rings at the tuned frequency, not somewhere else.
    {
        // A sustained tone at the tuned frequency builds up; the same tone
        // well off the tuning is held down by the comb.
        const auto onTune  = runSine (200.0f, 800.0f, 0.0f, 0.0f, 100.0f, 0.0f, 200.0);
        const auto offTune = runSine (200.0f, 800.0f, 0.0f, 0.0f, 100.0f, 0.0f, 330.0);

        const auto onLevel  = toneAmplitude (onTune, 0, 200.0, sampleRate,
                                             (int) (sampleRate * 1.5));
        const auto offLevel = toneAmplitude (offTune, 0, 330.0, sampleRate,
                                             (int) (sampleRate * 1.5));

        check (onLevel > 10.0 * juce::jmax (1.0e-6, offLevel),
               "the bank rings at its tuned frequency");
    }

    //==========================================================================
    // Decay decides how long the ring lasts.
    {
        const auto shortRing = runImpulse (200.0f, 60.0f, 0.0f, 0.0f, 100.0f, 0.0f, 1.2);
        const auto longRing  = runImpulse (200.0f, 1800.0f, 0.0f, 0.0f, 100.0f, 0.0f, 1.2);

        const auto shortTail = rmsBetween (shortRing, 0, (int) (sampleRate * 0.6),
                                           (int) (sampleRate * 1.0));
        const auto longTail  = rmsBetween (longRing, 0, (int) (sampleRate * 0.6),
                                           (int) (sampleRate * 1.0));

        check (longTail > 10.0 * juce::jmax (1.0e-6, shortTail),
               "a long decay keeps ringing where a short one has stopped");
    }

    //==========================================================================
    // Brightness mixes in the second and third partials.
    {
        // Drive each upper partial directly so only its own gain is measured.
        const auto darkOctave   = runSine (200.0f, 800.0f, 0.0f, 0.0f, 100.0f, 0.0f, 400.0);
        const auto brightOctave = runSine (200.0f, 800.0f, 0.0f, 100.0f, 100.0f, 0.0f, 400.0);

        const auto measureStart = (int) (sampleRate * 1.5);
        const auto darkLevel   = toneAmplitude (darkOctave, 0, 400.0, sampleRate, measureStart);
        const auto brightLevel = toneAmplitude (brightOctave, 0, 400.0, sampleRate, measureStart);

        check (brightLevel > 1.2 * juce::jmax (1.0e-6, darkLevel),
               "Brightness raises the level of the second partial");

        const auto darkTwelfth   = runSine (200.0f, 800.0f, 0.0f, 0.0f, 100.0f, 0.0f, 600.0);
        const auto brightTwelfth = runSine (200.0f, 800.0f, 0.0f, 100.0f, 100.0f, 0.0f, 600.0);

        const auto darkThird   = toneAmplitude (darkTwelfth, 0, 600.0, sampleRate, measureStart);
        const auto brightThird = toneAmplitude (brightTwelfth, 0, 600.0, sampleRate, measureStart);

        check (brightThird > 1.2 * juce::jmax (1.0e-6, darkThird),
               "Brightness raises the third partial too");
    }

    //==========================================================================
    // Damping tames the high partials without touching the fundamental.
    {
        const auto open   = runSine (100.0f, 900.0f, 0.0f, 100.0f, 100.0f, 0.0f, 100.0);
        const auto damped = runSine (100.0f, 900.0f, 100.0f, 100.0f, 100.0f, 0.0f, 100.0);

        const auto measureStart = (int) (sampleRate * 1.5);
        const auto openThird   = toneAmplitude (open, 0, 300.0, sampleRate, measureStart);
        const auto dampedThird = toneAmplitude (damped, 0, 300.0, sampleRate, measureStart);
        const auto openRoot    = toneAmplitude (open, 0, 100.0, sampleRate, measureStart);
        const auto dampedRoot  = toneAmplitude (damped, 0, 100.0, sampleRate, measureStart);

        const auto thirdDrop = dampedThird / juce::jmax (1.0e-9, openThird);
        const auto rootDrop  = dampedRoot / juce::jmax (1.0e-9, openRoot);

        check (dampedThird < 0.6 * openThird, "Damping reduces the high partials");
        check (thirdDrop < rootDrop,
               "Damping takes more from the high partial than from the fundamental");
    }

    //==========================================================================
    // The output trim only scales the wet path, and the result stays bounded.
    {
        const auto unity = runImpulse (220.0f, 400.0f, 35.0f, 50.0f, 100.0f, 0.0f);
        const auto quiet = runImpulse (220.0f, 400.0f, 35.0f, 50.0f, 100.0f, -12.0f);

        const auto unityRms = rmsBetween (unity, 0, 0, (int) (sampleRate * 0.2));
        const auto quietRms = rmsBetween (quiet, 0, 0, (int) (sampleRate * 0.2));
        const auto ratio    = unityRms / juce::jmax (1.0e-9, quietRms);

        check (ratio > 3.0 && ratio < 5.0, "-12 dB on the output is a factor of four");

        float peak = 0.0f;

        for (int channel = 0; channel < unity.getNumChannels(); ++channel)
            peak = juce::jmax (peak, unity.getMagnitude (channel, 0, unity.getNumSamples()));

        check (peak < 4.0f, "the wet output stays bounded");
    }

    //==========================================================================
    // Both bypass routes end up as a bit-exact pass-through.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 220.0f);
        setParameterValue (processor, ParamIDs::decay, 800.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        // The first buffer carries the 20 ms fade out of the resonator.
        auto settling = makeSine (220.0, 0.5, 0.5f);
        processAll (processor, settling);

        auto buffer = makeSine (220.0, 0.5, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter leaves the signal untouched");

        MyFirstResonatorAudioProcessor hostBypassed;
        setParameterValue (hostBypassed, ParamIDs::tune, 220.0f);
        setParameterValue (hostBypassed, ParamIDs::decay, 800.0f);
        setParameterValue (hostBypassed, ParamIDs::mix, 100.0f);
        setParameterValue (hostBypassed, ParamIDs::bypass, 0.0f);

        prepare (hostBypassed);

        auto hostSettling = makeSine (220.0, 0.5, 0.5f);
        processAll (hostBypassed, hostSettling, true);

        auto hostBuffer = makeSine (220.0, 0.5, 0.5f);
        const auto hostReference = hostBuffer;
        processAll (hostBypassed, hostBuffer, true);

        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() leaves the signal untouched");
    }

    //==========================================================================
    // Silence in stays silent.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 220.0f);
        setParameterValue (processor, ParamIDs::decay, 2000.0f);
        setParameterValue (processor, ParamIDs::brightness, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();

        processAll (processor, buffer);

        juce::AudioBuffer<float> silence (2, buffer.getNumSamples());
        silence.clear();

        check (buffersMatch (buffer, silence), "silence in stays silent out");
    }

    //==========================================================================
    // Both channels resonate independently.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 220.0f);
        setParameterValue (processor, ParamIDs::decay, 600.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.5));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);   // left only

        processAll (processor, buffer);

        check (peakBetween (buffer, 0, (int) (sampleRate * 0.05),
                            (int) (sampleRate * 0.15)) > 0.002f,
               "the left channel rings");
        check (rmsBetween (buffer, 1, 0, buffer.getNumSamples()) < 1.0e-6,
               "the right channel stays silent when only the left is driven");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 200.0f);
        setParameterValue (processor, ParamIDs::decay, 600.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, sampleRate, 1);

        auto buffer = makeSine (200.0, 1.5, 0.5f);
        buffer.setSize (1, buffer.getNumSamples(), true, true, true);

        processAll (processor, buffer);

        check (toneAmplitude (buffer, 0, 200.0, sampleRate, (int) (sampleRate * 1.0)) > 0.02,
               "mono input resonates too");
    }

    //==========================================================================
    // The tuning follows the session sample rate.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 200.0f);
        setParameterValue (processor, ParamIDs::decay, 600.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, 96000.0);

        auto buffer = makeSine (200.0, 1.5, 0.5f, 96000.0);

        processAll (processor, buffer);

        check (toneAmplitude (buffer, 0, 200.0, 96000.0, (int) (96000.0 * 1.0)) > 0.02,
               "the bank resonates at 96 kHz too");
        check (toneAmplitude (buffer, 1, 200.0, 96000.0, (int) (96000.0 * 1.0)) > 0.02,
               "both channels resonate at 96 kHz");
    }

    //==========================================================================
    // A long run at an extreme setting never blows up.
    {
        MyFirstResonatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tune, 40.0f);
        setParameterValue (processor, ParamIDs::decay, 2000.0f);
        setParameterValue (processor, ParamIDs::damping, 0.0f);
        setParameterValue (processor, ParamIDs::brightness, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        auto buffer = makeSine (40.0, 4.0, 0.9f);
        processAll (processor, buffer);

        bool finite = true;
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (samples[i]);

            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));
        }

        check (finite, "maximum decay never produces NaN or infinity");
        check (peak < 20.0f, "maximum decay stays bounded");
    }

    return report();
}
