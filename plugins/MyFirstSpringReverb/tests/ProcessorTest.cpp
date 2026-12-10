// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <string>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstSpringReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpringReverbAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpringReverbAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        if (std::abs (amplitude - 1.0f) > 1.0e-6f)
            buffer.applyGain (amplitude);

        return buffer;
    }

    juce::AudioBuffer<float> makeImpulse (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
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

    // Ratio of first-difference energy to total energy: a cheap stand-in for
    // "how much high frequency is left" in a tail.
    double highFrequencyRatio (const juce::AudioBuffer<float>& buffer, int channel,
                               int start, int length)
    {
        double energy = 0.0;
        double differenceEnergy = 0.0;

        for (int i = 1; i < length; ++i)
        {
            const auto current  = (double) buffer.getSample (channel, start + i);
            const auto previous = (double) buffer.getSample (channel, start + i - 1);
            energy += current * current;
            differenceEnergy += (current - previous) * (current - previous);
        }

        return energy > 0.0 ? std::sqrt (differenceEnergy / energy) : 0.0;
    }

    float peak (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getMagnitude (0, buffer.getNumSamples());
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

int main()
{
    // A dry mix must pass the input through bit for bit.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix 0 % passes the dry signal through unchanged");
    }

    // The bypass parameter must reach the same place as a dry mix.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter returns the dry signal");
    }

    // Host bypass is a separate code path and must fade to the same dry signal.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 1.0);
        auto reference = buffer;
        processAll (processor, buffer, true);

        const auto start = (int) (sampleRate * 0.1);
        const auto length = buffer.getNumSamples() - start;
        juce::AudioBuffer<float> tail (buffer.getArrayOfWritePointers(), 2, start, length);
        juce::AudioBuffer<float> dryTail (reference.getArrayOfWritePointers(), 2, start, length);

        check (buffersMatch (tail, dryTail, 1.0e-6f),
               "processBlockBypassed crossfades to the dry signal");
    }

    // An impulse has to produce a tail that is still there 200 ms later.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::damping, 8000.0f);
        prepare (processor);

        auto buffer = makeImpulse (0.6);
        processAll (processor, buffer);

        const auto start = (int) (sampleRate * 0.2);
        const auto length = (int) (sampleRate * 0.2);
        const auto tailPeak = buffer.getMagnitude (start, length);
        check (isFinite (buffer), "the impulse response stays finite");
        check (tailPeak > 2.0e-4f, "the impulse still rings 200 ms later");
    }

    // A long decay must hold energy where a short one has already died away.
    {
        MyFirstSpringReverbAudioProcessor processorA;
        setParameterValue (processorA, ParamIDs::mix, 100.0f);
        setParameterValue (processorA, ParamIDs::decay, 0.3f);
        setParameterValue (processorA, ParamIDs::damping, 12000.0f);
        prepare (processorA);

        auto shortTail = makeImpulse (1.5);
        processAll (processorA, shortTail);

        MyFirstSpringReverbAudioProcessor processorB;
        setParameterValue (processorB, ParamIDs::mix, 100.0f);
        setParameterValue (processorB, ParamIDs::decay, 8.0f);
        setParameterValue (processorB, ParamIDs::damping, 12000.0f);
        prepare (processorB);

        auto longTail = makeImpulse (1.5);
        processAll (processorB, longTail);

        const auto start = (int) (sampleRate * 0.9);
        const auto length = (int) (sampleRate * 0.2);
        const auto shortDb = rmsDb (shortTail, 0, start, length);
        const auto longDb  = rmsDb (longTail, 0, start, length);

        check (longDb > shortDb + 20.0, "a long decay rings at least 20 dB longer than a short one");
    }

    // Damping has to remove high frequency from the tail, not just level.
    {
        MyFirstSpringReverbAudioProcessor processorLow;
        setParameterValue (processorLow, ParamIDs::mix, 100.0f);
        setParameterValue (processorLow, ParamIDs::decay, 3.0f);
        setParameterValue (processorLow, ParamIDs::damping, 800.0f);
        prepare (processorLow);

        auto lowDamping = makeImpulse (0.6);
        processAll (processorLow, lowDamping);

        MyFirstSpringReverbAudioProcessor processorHigh;
        setParameterValue (processorHigh, ParamIDs::mix, 100.0f);
        setParameterValue (processorHigh, ParamIDs::decay, 3.0f);
        setParameterValue (processorHigh, ParamIDs::damping, 12000.0f);
        prepare (processorHigh);

        auto highDamping = makeImpulse (0.6);
        processAll (processorHigh, highDamping);

        const auto start = (int) (sampleRate * 0.1);
        const auto length = (int) (sampleRate * 0.3);
        const auto lowRatio  = highFrequencyRatio (lowDamping, 0, start, length);
        const auto highRatio = highFrequencyRatio (highDamping, 0, start, length);

        check (lowRatio < highRatio * 0.8,
               "damping removes high frequency from the tail, not just level");
    }

    // Width 0 must collapse the wet signal to mono; width 100 must not.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto monoWidth = makeSine (220.0, 0.5);
        processAll (processor, monoWidth);

        float widest = 0.0f;

        for (int i = 0; i < monoWidth.getNumSamples(); ++i)
            widest = juce::jmax (widest, std::abs (monoWidth.getSample (0, i)
                                                   - monoWidth.getSample (1, i)));

        check (widest < 1.0e-6f, "width 0 % makes the wet signal mono");

        MyFirstSpringReverbAudioProcessor wideProcessor;
        setParameterValue (wideProcessor, ParamIDs::mix, 100.0f);
        setParameterValue (wideProcessor, ParamIDs::width, 100.0f);
        prepare (wideProcessor);

        auto wide = makeSine (220.0, 0.5);
        processAll (wideProcessor, wide);

        float side = 0.0f;

        for (int i = 0; i < wide.getNumSamples(); ++i)
            side = juce::jmax (side, std::abs (wide.getSample (0, i) - wide.getSample (1, i)));

        check (side > 1.0e-4f, "width 100 % decorrelates the two sides");
    }

    // Everything at the top of its range must stay bounded.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 10.0f);
        setParameterValue (processor, ParamIDs::tension, 130.0f);
        setParameterValue (processor, ParamIDs::drive, 100.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        setParameterValue (processor, ParamIDs::damping, 14000.0f);
        prepare (processor);

        auto buffer = makeSine (80.0, 2.0, 1.0f);
        processAll (processor, buffer);

        check (isFinite (buffer), "the maximum settings stay finite");
        check (peak (buffer) < 8.0f, "the maximum settings stay bounded");
    }

    // The meter holds its peak until it is read, then clears.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.5);
        processAll (processor, buffer);

        const auto level = processor.getWetLevelDb();
        check (level > -60.0f, "the wet meter reports the spring level");
        check (approxEqual (processor.getWetLevelDb(), -120.0f), "reading the meter clears it");
    }

    // The whole state has to survive a save and a load.
    {
        MyFirstSpringReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::decay, 4.2f);
        setParameterValue (processor, ParamIDs::damping, 3000.0f);
        setParameterValue (processor, ParamIDs::tension, 80.0f);
        setParameterValue (processor, ParamIDs::drive, 40.0f);
        setParameterValue (processor, ParamIDs::width, 30.0f);
        setParameterValue (processor, ParamIDs::mix, 70.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstSpringReverbAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto value = [&restored] (const char* id)
        {
            return restored.getValueTreeState().getRawParameterValue (id)->load();
        };

        check (std::abs (value (ParamIDs::decay) - 4.2f) < 1.0e-3f
               && std::abs (value (ParamIDs::damping) - 3000.0f) < 1.0f
               && std::abs (value (ParamIDs::tension) - 80.0f) < 1.0e-3f
               && std::abs (value (ParamIDs::drive) - 40.0f) < 1.0e-3f
               && std::abs (value (ParamIDs::width) - 30.0f) < 1.0e-3f
               && std::abs (value (ParamIDs::mix) - 70.0f) < 1.0e-3f
               && value (ParamIDs::bypass) > 0.5f,
               "the state saves and restores every parameter");
    }

    // Mono input has to work too.
    {
        MyFirstSpringReverbAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.3));
        fillWithSine (buffer, 220.0, sampleRate);

        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);
            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 1, start, length);
            processor.processBlock (view, midi);
        }

        check (isFinite (buffer) && peak (buffer) > 0.0f, "mono input is processed");
    }

    // The editor builds and sizes itself.
    {
        MyFirstSpringReverbAudioProcessor processor;
        prepare (processor);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        check (editor != nullptr && editor->getWidth() > 0 && editor->getHeight() > 0,
               "the editor builds at a usable size");
    }

    check (std::string (MyFirstSpringReverbAudioProcessor().getName().toRawUTF8())
               == "MyFirstSpringReverb",
           "the plugin reports its name");

    return report();
}
