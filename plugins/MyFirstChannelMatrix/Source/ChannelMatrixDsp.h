#pragma once

// Gain helpers for the channel matrix. The matrix itself is four scalar gains
// plus two polarity flips, so there is nothing here that can allocate: a mute
// returns exactly zero, which keeps the identity setting bit-transparent.

#include <cmath>

namespace waives::channelmatrix
{
    inline constexpr float muteThresholdDb = -59.9f;

    inline float gainFromDecibels (float decibels) noexcept
    {
        return decibels <= muteThresholdDb ? 0.0f : std::pow (10.0f, decibels * 0.05f);
    }
}
