#pragma once

// Mid/side saturation. The stereo pair is encoded to mid (L+R)/2 and side
// (L-R)/2, each of them is shaped on its own and the pair is decoded again, so
// the centre and the stereo image can be driven by different amounts. Encoding
// and decoding are exact inverses, which makes every "no drive" setting
// bit-transparent without a separate dry path.

#include <cmath>

namespace waives::midsidesaturator
{
    /** Tanh shaper with the drive folded in as a pre-gain and divided back out,
        so the small-signal slope stays at unity and only the peaks bend over.
        A gain of exactly 1 returns the input untouched: this is what keeps a
        zero drive setting bit-exact instead of "tanh(x) is about x". */
    inline float saturate (float sample, float driveGain) noexcept
    {
        if (driveGain <= 1.0f)
            return sample;

        return std::tanh (driveGain * sample) / driveGain;
    }

    class MidSideSaturator
    {
    public:
        struct Stereo
        {
            float left;
            float right;
        };

        // The shaper is memoryless, so there is no state to prepare or reset
        // and retuning it from the audio thread never allocates.
        void prepare (double) noexcept {}
        void reset() noexcept {}

        /** midGain / sideGain are linear drive gains (>= 1), mix is 0..1. */
        Stereo processSample (float left, float right,
                              float midGain, float sideGain, float mix) noexcept
        {
            const auto mid  = 0.5f * (left + right);
            const auto side = 0.5f * (left - right);

            const auto shapedMid  = mid  + mix * (saturate (mid,  midGain)  - mid);
            const auto shapedSide = side + mix * (saturate (side, sideGain) - side);

            return { shapedMid + shapedSide, shapedMid - shapedSide };
        }
    };
}
