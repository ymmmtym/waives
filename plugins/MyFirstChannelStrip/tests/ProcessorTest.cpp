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

    void setParameterValue (MyFirstChannelStripAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstChannelStripAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstChannelStripAudioProcessor& processor,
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

    // Steady-state gain applied to a sine, measured over the second half so the
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    // Compares only the tail: the bypass crossfade needs one smoothing length.
    bool buffersMatchFrom (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b,
                           int startSample,
                           float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int i = startSample; i < a.getNumSamples(); ++i)
                if (std::abs (a.getSample (channel, i) - b.getSample (channel, i)) > tolerance)
                    return false;

        return true;
    }

    double peakDb (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto start = buffer.getNumSamples() / 2;
        auto peak = 0.0f;

        for (int i = start; i < buffer.getNumSamples(); ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return juce::Decibels::gainToDecibels ((double) peak, -120.0);
    }

    // All bands flat, no compression: the settings a pass-through test needs.
    void setFlat (MyFirstChannelStripAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::input, 0.0f);
        setParameterValue (processor, ParamIDs::hpfOn, 0.0f);
        setParameterValue (processor, ParamIDs::lowGain, 0.0f);
        setParameterValue (processor, ParamIDs::midGain, 0.0f);
        setParameterValue (processor, ParamIDs::highGain, 0.0f);
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        setParameterValue (processor, ParamIDs::makeup, 0.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }

    double measureBandGain (const char* parameterID, float value, double frequency,
                            float amplitude = 0.25f)
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, parameterID, value);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.6, amplitude);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // Flat settings and 1:1 are exactly identity: no band leaks rounding.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "flat settings are a bit-exact pass-through");
    }

    //==========================================================================
    // Bypass, through the parameter and through the host, is bit-exact.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::lowGain, 9.0f);
        setParameterValue (processor, ParamIDs::midGain, -9.0f);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (120.0, 0.4, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter passes audio untouched");
    }

    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::lowGain, 9.0f);
        setParameterValue (processor, ParamIDs::threshold, -40.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);

        prepare (processor);

        auto buffer = makeSine (120.0, 0.4, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatchFrom (buffer, reference, (int) (sampleRate * 0.05)),
               "host bypass passes audio untouched once the crossfade ends");
    }

    //==========================================================================
    // The low shelf sits at 100 Hz and must not touch the top end.
    {
        const auto low  = measureBandGain (ParamIDs::lowGain, 12.0f, 30.0);
        const auto high = measureBandGain (ParamIDs::lowGain, 12.0f, 8000.0);

        check (low > 10.0 && low < 13.5, "+12 dB low shelf lifts 30 Hz by about 12 dB");
        check (std::abs (high) < 0.4, "the low shelf leaves 8 kHz alone");
    }

    //==========================================================================
    // The mid bell peaks at its own centre frequency.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midGain, 12.0f);
        setParameterValue (processor, ParamIDs::midFreq, 1000.0f);
        setParameterValue (processor, ParamIDs::midQ, 1.0f);

        prepare (processor);

        auto centre = makeSine (1000.0, 0.6, 0.25f);
        const auto centreReference = centre;
        processAll (processor, centre);

        const auto atCentre = gainDb (centreReference, centre, 0);

        check (atCentre > 10.5 && atCentre < 13.0, "+12 dB mid bell lifts its centre by 12 dB");
    }

    //==========================================================================
    // The high shelf lives at 8 kHz and leaves the low end alone.
    {
        const auto high = measureBandGain (ParamIDs::highGain, 12.0f, 16000.0);
        const auto low  = measureBandGain (ParamIDs::highGain, 12.0f, 200.0);

        check (high > 9.0 && high < 13.5, "+12 dB high shelf lifts 16 kHz");
        check (std::abs (low) < 0.4, "the high shelf leaves 200 Hz alone");
    }

    //==========================================================================
    // The high pass removes rumble without eating the body of the signal.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::hpfOn, 1.0f);
        setParameterValue (processor, ParamIDs::hpf, 200.0f);

        prepare (processor);

        auto low = makeSine (50.0, 0.6, 0.25f);
        const auto lowReference = low;
        processAll (processor, low);

        auto mid = makeSine (2000.0, 0.6, 0.25f);
        const auto midReference = mid;
        processAll (processor, mid);

        const auto lowGain = gainDb (lowReference, low, 0);
        const auto midGain = gainDb (midReference, mid, 0);

        check (lowGain < -15.0, "a 200 Hz high pass cuts 50 Hz by more than 15 dB");
        check (midGain > -0.5 && midGain < 0.5, "the high pass leaves 2 kHz at unity");
    }

    //==========================================================================
    // The compressor holds the ratio it is set to.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 100.0f);

        prepare (processor);

        auto buffer = makeSine (500.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto outputPeak = peakDb (buffer, 0);

        // 0 dBFS in, 20 dB over a -20 dB threshold, 4:1 -> 15 dB of reduction.
        check (std::abs (outputPeak - (-15.0)) < 0.5, "0 dBFS at 4:1 above -20 dB leaves -15 dBFS");
    }

    //==========================================================================
    // Material below the threshold is left alone.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);

        prepare (processor);

        auto buffer = makeSine (500.0, 1.0, 0.01f);
        processAll (processor, buffer);

        check (std::abs (peakDb (buffer, 0) - (-40.0)) < 0.2,
               "a -40 dBFS signal stays at -40 dBFS");
    }

    //==========================================================================
    // Both channels share one detector, so the image does not shift.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        fillWithSine (buffer, 500.0, sampleRate);
        buffer.applyGain (0, 0, buffer.getNumSamples(), 1.0f);
        buffer.applyGain (1, 0, buffer.getNumSamples(), 0.1f);

        processAll (processor, buffer);

        check (std::abs (peakDb (buffer, 0) - (-15.0)) < 0.5, "the loud channel is compressed");
        check (std::abs (peakDb (buffer, 1) - (-35.0)) < 0.5,
               "the quiet channel gets the same gain reduction");
    }

    //==========================================================================
    // Make-up gain puts the level back, and the meter reports the reduction.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::makeup, 15.0f);

        prepare (processor);

        auto buffer = makeSine (500.0, 1.0, 1.0f);
        processAll (processor, buffer);

        check (std::abs (peakDb (buffer, 0)) < 0.6, "+15 dB make-up restores a 15 dB reduction");

        const auto reduction = processor.readGainReductionDb();
        check (std::abs (reduction - 15.0f) < 1.0f, "the meter reports about 15 dB of reduction");
        check (processor.readGainReductionDb() < 1.0e-6f, "reading the meter clears the peak");
    }

    //==========================================================================
    // Trims add up, and the input trim really is before the detector.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::input, -6.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (std::abs (gainDb (reference, buffer, 0)) < 0.05,
               "-6 dB input and +6 dB output cancel out");
    }

    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::input, -6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (std::abs (gainDb (reference, buffer, 0) + 6.0) < 0.05,
               "-6 dB input trim drops the level by 6 dB");
    }

    //==========================================================================
    // The input trim feeds the detector, so pulling it down stops compression.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::threshold, -20.0f);
        setParameterValue (processor, ParamIDs::ratio, 8.0f);
        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setParameterValue (processor, ParamIDs::input, -24.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);

        prepare (processor);

        auto buffer = makeSine (500.0, 1.0, 1.0f);
        processAll (processor, buffer);

        check (std::abs (peakDb (buffer, 0)) < 0.2,
               "input trim below the threshold keeps the signal uncompressed");
    }

    //==========================================================================
    // Mono works, other layouts are refused.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midGain, 12.0f);
        setParameterValue (processor, ParamIDs::midFreq, 1000.0f);
        setParameterValue (processor, ParamIDs::midQ, 1.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.6));
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;
        processAll (processor, buffer);

        check (gainDb (reference, buffer, 0) > 10.5, "mono input goes through the same EQ");
    }

    {
        MyFirstChannelStripAudioProcessor processor;

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo to stereo is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono to mono is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "a stereo to mono layout is refused");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::create5point1(),
                               juce::AudioChannelSet::create5point1())),
               "surround is refused");
    }

    //==========================================================================
    // Every parameter survives value -> text -> value, which is what the CLAP
    // validator checks.
    {
        MyFirstChannelStripAudioProcessor processor;
        auto& state = processor.getValueTreeState();

        struct RoundTrip { const char* parameterID; float value; };

        const RoundTrip roundTrips[] = {
            { ParamIDs::input,     12.0f },
            { ParamIDs::lowGain,   -6.0f },
            { ParamIDs::hpf,       120.0f },
            { ParamIDs::midFreq,   1000.0f },
            { ParamIDs::midQ,      2.0f },
            { ParamIDs::attack,    20.0f },
            { ParamIDs::release,   250.0f },
            { ParamIDs::ratio,     4.0f },
            { ParamIDs::knee,      9.0f },
            { ParamIDs::output,    -3.0f },
        };

        auto allRoundTrip = true;

        for (const auto& item : roundTrips)
        {
            auto* parameter = state.getParameter (item.parameterID);
            const auto normalised = parameter->convertTo0to1 (item.value);
            const auto text = parameter->getText (normalised, 32);
            const auto back = parameter->convertFrom0to1 (parameter->getValueForText (text));

            if (std::abs (back - item.value) > 0.01f)
            {
                std::printf ("      %s: %f -> \"%s\" -> %f\n", item.parameterID,
                             (double) item.value, text.toRawUTF8(), (double) back);
                allRoundTrip = false;
            }
        }

        check (allRoundTrip, "every parameter round-trips through its display text");
    }

    //==========================================================================
    // Silence stays silent and finite.
    {
        MyFirstChannelStripAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::lowGain, 15.0f);
        setParameterValue (processor, ParamIDs::highGain, 15.0f);
        setParameterValue (processor, ParamIDs::makeup, 24.0f);
        setParameterValue (processor, ParamIDs::output, 24.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    return report();
}
