#pragma once

// Vowel formant bank: three parallel band-pass sections per channel, tuned to
// the F1/F2/F3 resonances of a sung vowel. The vowel knob moves a position
// between five reference vowels and the coefficients are interpolated from it.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace waives::formant
{
    constexpr int numBands    = 3;
    constexpr int maxChannels = 2;
    constexpr int numVowels   = 5;

    struct FormantSet
    {
        std::array<float, numBands> frequency;
        std::array<float, numBands> q;
        std::array<float, numBands> gain;
    };

    // Male vowel formants (Hz), bandwidths expressed as Q, and a per-band gain
    // so the upper formants sit behind F1 the way they do in speech.
    inline const std::array<FormantSet, numVowels>& vowelTable() noexcept
    {
        static const std::array<FormantSet, numVowels> table { {
            { { 730.0f, 1090.0f, 2440.0f }, {  8.0f, 10.0f, 14.0f }, { 1.00f, 0.55f, 0.35f } },
            { { 530.0f, 1840.0f, 2480.0f }, {  8.0f, 11.0f, 15.0f }, { 1.00f, 0.50f, 0.40f } },
            { { 270.0f, 2290.0f, 3010.0f }, {  7.0f, 12.0f, 16.0f }, { 1.00f, 0.50f, 0.35f } },
            { { 570.0f,  840.0f, 2410.0f }, {  8.0f,  9.0f, 14.0f }, { 1.00f, 0.65f, 0.30f } },
            { { 300.0f,  870.0f, 2240.0f }, {  7.0f,  9.0f, 14.0f }, { 1.00f, 0.50f, 0.25f } }
        } };

        return table;
    }

    /** position is 0..4 (A..U). Frequencies are interpolated in log space so
        the formants glide evenly instead of racing at the top of the range. */
    inline FormantSet interpolate (float position) noexcept
    {
        const auto clamped = std::clamp (position, 0.0f, (float) (numVowels - 1));
        const auto lower   = (int) std::floor (clamped);
        const auto upper   = std::min (lower + 1, numVowels - 1);
        const auto mix     = clamped - (float) lower;

        const auto& a = vowelTable()[(size_t) lower];
        const auto& b = vowelTable()[(size_t) upper];

        FormantSet result {};

        for (int band = 0; band < numBands; ++band)
        {
            const auto index = (size_t) band;

            result.frequency[index] = std::exp (std::log (a.frequency[index]) * (1.0f - mix)
                                                + std::log (b.frequency[index]) * mix);
            result.q[index]    = a.q[index]    + mix * (b.q[index]    - a.q[index]);
            result.gain[index] = a.gain[index] + mix * (b.gain[index] - a.gain[index]);
        }

        return result;
    }

    class FormantBank
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            reset();
        }

        void reset() noexcept
        {
            for (auto& channel : sections)
                for (auto& section : channel)
                    section.reset();
        }

        /** Retunes all bands. shift scales the formant frequencies (vocal tract
            size), resonance scales the Q. */
        void setParameters (float position, float shift, float resonance) noexcept
        {
            const auto set = interpolate (position);

            for (int band = 0; band < numBands; ++band)
            {
                const auto index  = (size_t) band;
                const auto centre = (double) set.frequency[index] * (double) shift;
                const auto q      = (double) set.q[index] * (double) resonance;
                const auto gain   = set.gain[index];

                auto coefficients = waives::dsp::bandPass (sampleRate, centre, q);

                // Scaling the numerator scales the band gain; the poles stay
                // where they are, so the section stays stable.
                coefficients[0] *= gain;
                coefficients[1] *= gain;
                coefficients[2] *= gain;

                for (auto& channel : sections)
                    channel[index].setCoefficients (coefficients);
            }
        }

        float processSample (int channel, float input) noexcept
        {
            if (channel < 0 || channel >= maxChannels)
                return 0.0f;

            auto& channelSections = sections[(size_t) channel];
            float sum = 0.0f;

            for (auto& section : channelSections)
                sum += section.processSample (input);

            return sum;
        }

    private:
        double sampleRate = 48000.0;
        std::array<std::array<waives::dsp::Biquad, numBands>, maxChannels> sections {};
    };
}
