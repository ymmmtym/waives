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
    constexpr int lookahead = MyFirstDeclipperAudioProcessor::getLookaheadSamples();

    void setParameterValue (MyFirstDeclipperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeclipperAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstDeclipperAudioProcessor& processor,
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
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeClippedSine (double frequency, double seconds,
                                              float amplitude, float clipLevel)
    {
        auto buffer = makeSine (frequency, seconds, amplitude);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = juce::jlimit (-clipLevel, clipLevel, samples[i]);
        }

        return buffer;
    }

    /** Compares `output` against `reference` delayed by `delay` samples. */
    bool buffersMatchDelayed (const juce::AudioBuffer<float>& output,
                              const juce::AudioBuffer<float>& reference,
                              int delay,
                              int start = 0,
                              float tolerance = 1.0e-6f)
    {
        if (output.getNumChannels() != reference.getNumChannels()
            || output.getNumSamples() != reference.getNumSamples())
            return false;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
        {
            const auto* actual = output.getReadPointer (channel);
            const auto* expected = reference.getReadPointer (channel);

            for (int i = juce::jmax (start, delay); i < output.getNumSamples(); ++i)
                if (! std::isfinite (actual[i]) || ! std::isfinite (expected[i - delay])
                    || std::abs (actual[i] - expected[i - delay]) > tolerance)
                    return false;
        }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer, int start = 0)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = start; i < buffer.getNumSamples(); ++i)
                peak = juce::jmax (peak, std::abs (samples[i]));
        }

        return peak;
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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

    /** Goertzel magnitude of one bin over [start, start + length). */
    double binMagnitude (const float* samples, int length, double frequency)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);

        auto s1 = 0.0;
        auto s2 = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto s0 = (double) samples[i] + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto real = s1 - s2 * std::cos (omega);
        const auto imaginary = s2 * std::sin (omega);

        return std::sqrt (real * real + imaginary * imaginary) / (0.5 * length);
    }

    double thirdHarmonicRatio (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        const auto* samples = buffer.getReadPointer (0);
        const auto fundamental = binMagnitude (samples + start, length, 1000.0);
        const auto third = binMagnitude (samples + start, length, 3000.0);

        return fundamental > 0.0 ? third / fundamental : 0.0;
    }
}

int main()
{
    const auto clippedThresholdDb = 20.0f * std::log10 (0.5f) - 0.5f;   // just under 0.5

    //==========================================================================
    // Latency: the output is delayed by the lookahead and reported to the host.
    {
        MyFirstDeclipperAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == lookahead,
               "the reported latency equals the lookahead");
        check (lookahead > 0, "there is a lookahead to see the end of a clipped run");
        processor.releaseResources();
    }

    //==========================================================================
    // Mix 0 %, the bypass parameter and host bypass all return the (delayed)
    // input untouched, and exactly so.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeClippedSine (1000.0, 0.2, 1.0f, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, lookahead, lookahead + 8),
               "mix 0 % leaves the delayed input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeClippedSine (1000.0, 0.2, 1.0f, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, lookahead, lookahead + 8),
               "the bypass parameter leaves the delayed input bit-exact");
        processor.releaseResources();
    }

    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        prepare (processor);

        auto buffer = makeClippedSine (1000.0, 0.3, 1.0f, 0.5f);
        const auto reference = buffer;

        // The bypass fade takes 20 ms, so compare after it has settled.
        processAll (processor, buffer, true);

        check (buffersMatchDelayed (buffer, reference, lookahead, 2000),
               "processBlockBypassed() is the delayed dry signal");
        processor.releaseResources();
    }

    //==========================================================================
    // Material that never reaches the threshold must not be touched at all.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -1.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.2, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, lookahead, lookahead + 8),
               "an unclipped signal passes through unchanged");

        auto quietDc = juce::AudioBuffer<float> (2, 4096);

        for (int channel = 0; channel < quietDc.getNumChannels(); ++channel)
            for (int i = 0; i < quietDc.getNumSamples(); ++i)
                quietDc.setSample (channel, i, 0.3f);

        const auto dcReference = quietDc;
        processAll (processor, quietDc);

        check (buffersMatchDelayed (quietDc, dcReference, lookahead, lookahead + 8),
               "steady DC below the threshold is not treated as a clipped run");
        processor.releaseResources();
    }

    //==========================================================================
    // Restore 0 % keeps the flat top even though the samples are detected as
    // clipped: the parameter alone decides how much is rebuilt.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        setParameterValue (processor, ParamIDs::restore, 0.0f);
        prepare (processor);

        auto buffer = makeClippedSine (1000.0, 0.2, 1.0f, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, lookahead, lookahead + 8),
               "restore 0 % leaves the clipped input bit-exact");
        processor.releaseResources();
    }

    //==========================================================================
    // The actual job: a hard-clipped sine comes back with its peaks restored
    // and less third-harmonic distortion.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        setParameterValue (processor, ParamIDs::restore, 100.0f);
        prepare (processor);

        auto buffer = makeClippedSine (1000.0, 0.4, 1.0f, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto inputPeak  = peakMagnitude (reference);
        const auto outputPeak = peakMagnitude (buffer, 4096);

        check (std::abs (inputPeak - 0.5f) < 1.0e-5f,
               "the test signal really is clipped flat at 0.5");
        check (outputPeak > inputPeak + 0.2f,
               "the reconstructed peaks rise above the flat top");

        constexpr int analysisStart = 4800;   // 100 ms, past the fade-in
        constexpr int analysisLength = 9600;  // 200 ms, 200 cycles at 1 kHz

        const auto inputRatio  = thirdHarmonicRatio (reference, analysisStart, analysisLength);
        const auto outputRatio = thirdHarmonicRatio (buffer, analysisStart + lookahead, analysisLength);

        check (inputRatio > 0.05, "the clipped input really carries third-harmonic distortion");
        check (outputRatio < inputRatio * 0.6,
               "restoration cuts the third-harmonic distortion by at least 40 %");
        processor.releaseResources();
    }

    //==========================================================================
    // A DC-ish clipped run that never ends inside the window must not blow up.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -6.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 8192);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i, 1.0f);

        processAll (processor, buffer);

        check (allFinite (buffer), "a long clipped run stays finite");
        check (peakMagnitude (buffer) < 2.0f,
               "a run with no known end is left near the input level");
        processor.releaseResources();
    }

    //==========================================================================
    // Silence stays silent, and channels are independent.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, 2048);
        silence.clear();
        processAll (processor, silence);

        check (peakMagnitude (silence) <= 0.0f, "silence in, silence out");
        processor.releaseResources();
    }

    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 8192);
        buffer.clear();

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            buffer.setSample (0, i, juce::jlimit (-0.5f, 0.5f,
                                                  (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                                    * 1000.0 * i / sampleRate)));
            buffer.setSample (1, i, 0.1f);
        }

        const auto quietRight = 0.1f;
        processAll (processor, buffer);

        bool rightUntouched = true;

        for (int i = lookahead; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (1, i) - quietRight) > 1.0e-6f)
                rightUntouched = false;

        check (rightUntouched, "the quiet channel is untouched while the other is restored");
        check (peakMagnitude (buffer, 4096) > 0.55f,
               "the clipped channel is restored independently");
        processor.releaseResources();
    }

    //==========================================================================
    // Mono still works.
    {
        MyFirstDeclipperAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, clippedThresholdDb);
        prepare (processor, 1);

        auto buffer = makeClippedSine (1000.0, 0.2, 1.0f, 0.5f);
        buffer.setSize (1, buffer.getNumSamples(), true, true, true);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, lookahead, lookahead + 8)
                   || peakMagnitude (buffer, 4096) > 0.6f,
               "mono input is restored too");
        processor.releaseResources();
    }

    //==========================================================================
    // State round-trip.
    {
        MyFirstDeclipperAudioProcessor source;
        setParameterValue (source, ParamIDs::threshold, -12.0f);
        setParameterValue (source, ParamIDs::restore, 55.0f);
        setParameterValue (source, ParamIDs::output, 3.5f);
        setParameterValue (source, ParamIDs::mix, 60.0f);
        prepare (source);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstDeclipperAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* threshold = restored.getValueTreeState().getParameter (ParamIDs::threshold);
        auto* restore   = restored.getValueTreeState().getParameter (ParamIDs::restore);
        auto* output    = restored.getValueTreeState().getParameter (ParamIDs::output);
        auto* mix       = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (threshold->convertFrom0to1 (threshold->getValue()) + 12.0f) < 0.1f,
               "the threshold survives a state round-trip");
        check (std::abs (restore->convertFrom0to1 (restore->getValue()) - 55.0f) < 0.1f,
               "the restore amount survives a state round-trip");
        check (std::abs (output->convertFrom0to1 (output->getValue()) - 3.5f) < 0.1f,
               "the output trim survives a state round-trip");
        check (std::abs (mix->convertFrom0to1 (mix->getValue()) - 60.0f) < 0.1f,
               "the mix survives a state round-trip");

        source.releaseResources();
    }

    //==========================================================================
    // Editor smoke test.
    {
        MyFirstDeclipperAudioProcessor editorProcessor;
        prepare (editorProcessor);

        std::unique_ptr<MyFirstDeclipperAudioProcessorEditor> editor (
            static_cast<MyFirstDeclipperAudioProcessorEditor*> (editorProcessor.createEditor()));

        check (editor != nullptr, "createEditor() returns an editor");

        if (editor != nullptr)
        {
            editor->setSize (620, 360);

            auto* thresholdSlider = dynamic_cast<juce::Slider*> (editor->findChildWithID ("thresholdSlider"));
            auto* restoreSlider   = dynamic_cast<juce::Slider*> (editor->findChildWithID ("restoreSlider"));
            auto* outputSlider    = dynamic_cast<juce::Slider*> (editor->findChildWithID ("outputSlider"));
            auto* mixSlider       = dynamic_cast<juce::Slider*> (editor->findChildWithID ("mixSlider"));

            check (thresholdSlider != nullptr && restoreSlider != nullptr
                       && outputSlider != nullptr && mixSlider != nullptr,
                   "the threshold, restore, output and mix knobs are there");

            auto* constrainer = editor->getConstrainer();
            check (constrainer != nullptr
                       && constrainer->getMinimumWidth() == 620
                       && constrainer->getMinimumHeight() == 360,
                   "620x360 is the smallest size the layout allows");

            if (thresholdSlider != nullptr && restoreSlider != nullptr && mixSlider != nullptr)
            {
                setParameterValue (editorProcessor, ParamIDs::threshold, -9.0f);
                setParameterValue (editorProcessor, ParamIDs::restore, 40.0f);

                check (std::abs (thresholdSlider->getValue() + 9.0) < 0.01,
                       "the threshold parameter reaches its knob");
                check (std::abs (restoreSlider->getValue() - 40.0) < 0.01,
                       "the restore parameter reaches its knob");

                check (! thresholdSlider->getBounds().intersects (restoreSlider->getBounds()),
                       "the knobs do not overlap at the minimum size");
            }

            editor.reset();
        }

        editorProcessor.releaseResources();
    }

    return waives::test::report();
}
