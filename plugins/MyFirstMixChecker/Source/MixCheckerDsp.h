#pragma once

// Monitoring chain for MyFirstMixChecker: a transposed direct form II biquad,
// the three-filter speaker simulation built from it, and the profile table.
// Everything here is fixed-size so processBlock() never allocates.

#include "WaivesDsp.h"

#include <algorithm>
#include <array>

namespace waives::mixchecker
{
    struct Biquad
    {
        waives::dsp::Coefficients coefficients = waives::dsp::identity();
        float z1 = 0.0f;
        float z2 = 0.0f;

        void setCoefficients (const waives::dsp::Coefficients& newCoefficients) noexcept
        {
            coefficients = newCoefficients;
        }

        void reset() noexcept
        {
            z1 = 0.0f;
            z2 = 0.0f;
        }

        void copyStateFrom (const Biquad& other) noexcept
        {
            z1 = other.z1;
            z2 = other.z2;
        }

        float processSample (float input) noexcept
        {
            const auto output = coefficients[0] * input + z1;
            z1 = coefficients[1] * input - coefficients[3] * output + z2;
            z2 = coefficients[2] * input - coefficients[4] * output;
            return output;
        }
    };

    struct Chain
    {
        Biquad highPass;
        Biquad lowPass;
        Biquad lowShelf;

        float processSample (float input) noexcept
        {
            return lowShelf.processSample (lowPass.processSample (highPass.processSample (input)));
        }

        void reset() noexcept
        {
            highPass.reset();
            lowPass.reset();
            lowShelf.reset();
        }

        void copyStateFrom (const Chain& other) noexcept
        {
            highPass.copyStateFrom (other.highPass);
            lowPass.copyStateFrom (other.lowPass);
            lowShelf.copyStateFrom (other.lowShelf);
        }
    };

    struct Profile
    {
        const char* name;
        double highPassHz;
        double lowPassHz;
        double shelfGainDb;
        double shelfHz;
    };

    // Corner frequencies are deliberately conservative: the point is to hear
    // what a small speaker loses, not to model one exactly.
    inline constexpr std::array<Profile, 6> profiles { {
        { "Full range",   0.0,     0.0,  0.0,   0.0 },
        { "Laptop",     180.0, 12000.0,  0.0,   0.0 },
        { "Phone",      400.0,  3500.0,  0.0,   0.0 },
        { "Auratone",    90.0, 10000.0,  0.0,   0.0 },
        { "Club",        35.0, 18000.0,  4.0,  90.0 },
        { "Car",         60.0,  8000.0,  6.0, 100.0 }
    } };

    inline int clampProfile (int index) noexcept
    {
        return std::clamp (index, 0, (int) profiles.size() - 1);
    }

    inline void setProfile (Chain& chain, double sampleRate, int profileIndex) noexcept
    {
        const auto& profile = profiles[(size_t) clampProfile (profileIndex)];

        chain.highPass.setCoefficients (
            profile.highPassHz > 0.0 ? waives::dsp::highPass (sampleRate, profile.highPassHz, 0.707)
                                     : waives::dsp::identity());
        chain.lowPass.setCoefficients (
            profile.lowPassHz > 0.0 ? waives::dsp::lowPass (sampleRate, profile.lowPassHz, 0.707)
                                    : waives::dsp::identity());
        chain.lowShelf.setCoefficients (
            std::abs (profile.shelfGainDb) > 1.0e-6
                ? waives::dsp::lowShelf (sampleRate, profile.shelfHz, profile.shelfGainDb)
                : waives::dsp::identity());
    }
}
