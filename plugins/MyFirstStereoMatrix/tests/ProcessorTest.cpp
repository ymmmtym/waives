// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <functional>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // 20 ms of smoothing at 48 kHz; everything after this is steady state.
    constexpr int settleSamples = 1200;

    void setParameterValue (MyFirstStereoMatrixAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstStereoMatrixAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstStereoMatrixAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false,
                     int chunkSize = blockSize)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize)
        {
            const auto length = juce::jmin (chunkSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    // Two different signals, so a swapped or folded channel is obvious.
    juce::AudioBuffer<float> makeInput (int numSamples = 48000)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);

        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < numSamples; ++i)
        {
            left[i]  = 0.5f * std::sin (0.05f * (float) i);
            right[i] = 0.3f * std::sin (0.031f * (float) i + 1.0f);
        }

        return buffer;
    }

    juce::AudioBuffer<float> render (const juce::AudioBuffer<float>& input,
                                     const std::function<void (MyFirstStereoMatrixAudioProcessor&)>& setup,
                                     bool hostBypass = false,
                                     int chunkSize = blockSize,
                                     int channels = 2)
    {
        MyFirstStereoMatrixAudioProcessor processor;
        setup (processor);
        prepare (processor, sampleRate, channels);

        auto buffer = input;
        processAll (processor, buffer, hostBypass, chunkSize);
        return buffer;
    }

    void setAllCells (MyFirstStereoMatrixAudioProcessor& processor, float leftToLeft,
                      float leftToRight, float rightToLeft, float rightToRight)
    {
        setParameterValue (processor, ParamIDs::leftToLeft,   leftToLeft);
        setParameterValue (processor, ParamIDs::leftToRight,  leftToRight);
        setParameterValue (processor, ParamIDs::rightToLeft,  rightToLeft);
        setParameterValue (processor, ParamIDs::rightToRight, rightToRight);
    }

    float maxDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b,
                         int fromSample)
    {
        float worst = 0.0f;

        for (int channel = 0; channel < juce::jmin (a.getNumChannels(), b.getNumChannels()); ++channel)
            for (int i = fromSample; i < juce::jmin (a.getNumSamples(), b.getNumSamples()); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (channel, i) - b.getSample (channel, i)));

        return worst;
    }
}

int main()
{
    const auto input = makeInput();

    //==========================================================================
    // Defaults are a bit-exact pass-through: the cross cells read as "off" and
    // the diagonal is exactly 1.0, so nothing is rounded on the way through.
    {
        const auto output = render (input, [] (auto&) {});
        check (buffersMatch (input, output, 0.0f),
               "default settings are a bit-exact pass-through");
    }

    //==========================================================================
    // Channel swap: the cross cells at 0 dB and the diagonal off.
    {
        const auto output = render (input, [] (auto& processor)
        {
            setAllCells (processor, -60.0f, 0.0f, 0.0f, -60.0f);
        });

        check (maxDifference (output, input, settleSamples) > 1.0e-3f,
               "swap really changes the output");
        check (std::abs (output.getSample (0, 30000) - input.getSample (1, 30000)) < 1.0e-6f
                   && std::abs (output.getSample (1, 30000) - input.getSample (0, 30000)) < 1.0e-6f,
               "left-to-right / right-to-left swap the channels");
    }

    //==========================================================================
    // Mono fold-down: every cell at -6.02 dB sums both inputs into both outputs.
    {
        constexpr float minusSixDb = -6.02f;
        const auto gain = juce::Decibels::decibelsToGain (minusSixDb);

        const auto output = render (input, [minusSixDb] (auto& processor)
        {
            setAllCells (processor, minusSixDb, minusSixDb, minusSixDb, minusSixDb);
        });

        float worst = 0.0f;

        for (int i = settleSamples; i < input.getNumSamples(); ++i)
        {
            const auto expected = gain * (input.getSample (0, i) + input.getSample (1, i));
            worst = juce::jmax (worst, std::abs (output.getSample (0, i) - expected));
            worst = juce::jmax (worst, std::abs (output.getSample (1, i) - expected));
        }

        check (worst < 2.0e-5f, "a full mono fold sums both inputs at -6 dB");
        check (std::abs (output.getSample (0, 30000) - output.getSample (1, 30000)) < 1.0e-7f,
               "a mono fold leaves both outputs identical");
    }

    //==========================================================================
    // A cell at the bottom of its range is exactly off, not -60 dB.
    {
        const auto output = render (input, [] (auto& processor)
        {
            setAllCells (processor, -60.0f, -60.0f, -60.0f, 0.0f);
        });

        float worst = 0.0f;

        for (int i = settleSamples; i < input.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (output.getSample (0, i)));

        check (worst == 0.0f, "the left output is silent when both left cells are off");
        float rightWorst = 0.0f;

        for (int i = settleSamples; i < input.getNumSamples(); ++i)
            rightWorst = juce::jmax (rightWorst,
                                     std::abs (output.getSample (1, i) - input.getSample (1, i)));

        check (rightWorst < 1.0e-6f, "the right output still passes its own input");
    }

    //==========================================================================
    // Polarity: the invert switch turns the same gain into a sign flip.
    {
        const auto output = render (input, [] (auto& processor)
        {
            setParameterValue (processor, ParamIDs::invertLeftToLeft, 1.0f);
        });

        float worst = 0.0f;

        for (int i = settleSamples; i < input.getNumSamples(); ++i)
        {
            worst = juce::jmax (worst, std::abs (output.getSample (0, i) + input.getSample (0, i)));
            worst = juce::jmax (worst, std::abs (output.getSample (1, i) - input.getSample (1, i)));
        }

        check (worst < 1.0e-6f, "the invert switch flips the polarity of one cell only");
    }

    //==========================================================================
    // Mid/side: (L+R)/2 and (L-R)/2 on the two outputs.
    {
        const auto output = render (input, [] (auto& processor)
        {
            setAllCells (processor, -6.02f, -6.02f, -6.02f, -6.02f);
            setParameterValue (processor, ParamIDs::invertRightToRight, 1.0f);
        });

        const auto gain = juce::Decibels::decibelsToGain (-6.02f);

        float worst = 0.0f;

        for (int i = settleSamples; i < input.getNumSamples(); ++i)
        {
            const auto mid  = gain * (input.getSample (0, i) + input.getSample (1, i));
            const auto side = gain * (input.getSample (0, i) - input.getSample (1, i));

            worst = juce::jmax (worst, std::abs (output.getSample (0, i) - mid));
            worst = juce::jmax (worst, std::abs (output.getSample (1, i) - side));
        }

        check (worst < 2.0e-5f, "an inverted right-to-right cell gives a mid/side encode");
    }

    //==========================================================================
    // Both bypass routes are bit-exact, even with the matrix set to swap.
    {
        const auto setup = [] (auto& processor)
        {
            setAllCells (processor, -60.0f, 0.0f, 0.0f, -60.0f);
        };

        const auto parameterBypass = render (input, [&setup] (auto& processor)
        {
            setup (processor);
            setParameterValue (processor, ParamIDs::bypass, 1.0f);
        });

        check (buffersMatch (input, parameterBypass, 0.0f),
               "the bypass parameter passes the input through bit-exactly");

        // The host bypass route starts from the wet state the parameter left
        // behind, so the first 20 ms crossfade; after that it is bit-exact dry.
        const auto hostBypass = render (input, setup, true);
        check (maxDifference (input, hostBypass, settleSamples) == 0.0f,
               "processBlockBypassed() settles on the bit-exact dry signal");
    }

    //==========================================================================
    // The matrix is per sample, so the block size cannot change the result.
    {
        const auto setup = [] (auto& processor)
        {
            setAllCells (processor, -6.02f, -6.02f, -6.02f, -6.02f);
        };

        const auto small = render (input, setup, false, 64);
        const auto large = render (input, setup, false, 512);

        check (maxDifference (small, large, 0) == 0.0f,
               "the output does not depend on the block size");
    }

    //==========================================================================
    // A mono buffer only has the left-to-left path.
    {
        juce::AudioBuffer<float> mono (1, 48000);
        mono.copyFrom (0, 0, input, 0, 0, 48000);

        MyFirstStereoMatrixAudioProcessor processor;
        setAllCells (processor, -6.02f, 0.0f, 0.0f, 0.0f);
        prepare (processor, sampleRate, 1);

        auto buffer = mono;
        processAll (processor, buffer);

        const auto gain = juce::Decibels::decibelsToGain (-6.02f);

        float worst = 0.0f;

        for (int i = settleSamples; i < mono.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (buffer.getSample (0, i)
                                                 - gain * mono.getSample (0, i)));

        check (worst < 2.0e-5f, "a mono buffer follows the left-to-left cell");
    }

    //==========================================================================
    // Parameter text round-trips, including the "Off" label at the bottom.
    {
        MyFirstStereoMatrixAudioProcessor processor;

        bool roundTripOk = true;

        for (const auto* id : { ParamIDs::leftToLeft, ParamIDs::leftToRight,
                                ParamIDs::rightToLeft, ParamIDs::rightToRight })
        {
            auto* parameter = processor.getValueTreeState().getParameter (id);

            for (const auto normalised : { 0.0f, 0.25f, 0.5f, 1.0f })
            {
                const auto text = parameter->getText (normalised, 32);
                const auto back = parameter->getValueForText (text);

                roundTripOk = roundTripOk && std::abs (back - normalised) < 1.0e-4f;
            }
        }

        check (roundTripOk, "value -> text -> value round-trips for every matrix cell");
        check (processor.getValueTreeState().getParameter (ParamIDs::leftToRight)
                       ->getText (0.0f, 32) == "Off",
               "the bottom of the gain range reads as Off");
    }

    //==========================================================================
    // State survives a save / restore cycle.
    {
        MyFirstStereoMatrixAudioProcessor source;
        setAllCells (source, -3.0f, -12.0f, 2.5f, -6.0f);
        setParameterValue (source, ParamIDs::invertRightToLeft, 1.0f);

        juce::MemoryBlock state;
        source.getStateInformation (state);

        MyFirstStereoMatrixAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto& tree = restored.getValueTreeState();
        const auto read = [&tree] (const char* id)
        {
            auto* parameter = tree.getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (read (ParamIDs::leftToLeft) - -3.0f) < 0.01f
                   && std::abs (read (ParamIDs::leftToRight) - -12.0f) < 0.01f
                   && std::abs (read (ParamIDs::rightToLeft) - 2.5f) < 0.01f
                   && std::abs (read (ParamIDs::rightToRight) - -6.0f) < 0.01f
                   && read (ParamIDs::invertRightToLeft) > 0.5f,
               "the matrix and its polarity switches survive a state round-trip");
    }

    return report();
}
