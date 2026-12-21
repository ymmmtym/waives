# MyFirstMultibandExpander — three-band downward expander

Reduces bleed, room noise and instrument spill without gating the whole signal.
The input is split into low, mid and high bands, and each band has its own
level detector. Quiet material below the threshold is pushed down by the
selected ratio, while anything above the threshold passes untouched.

Downward expansion is the mirror image of upward compression: instead of
lifting quiet detail, it increases the distance between the loud and quiet
parts. Used gently on drum room mics, guitar amps or vocal booths, it keeps
the attack and body of the source while the noise between phrases drops away.
Because the bands are detected independently, a loud low end does not stop the
high band from being cleaned up.

## Parameters

| Parameter | Range | Default | Description |
|-----------|-------|---------|-------------|
| Low Crossover | 20 Hz – 1 kHz | 200 Hz | Boundary between the low and mid bands. |
| High Crossover | 500 Hz – 20 kHz | 4 kHz | Boundary between the mid and high bands. |
| Threshold | -80 – 0 dB | -40 dB | Bands below this level are pushed down. |
| Ratio | 1:1 – 10:1 | 2:1 | How strongly quiet material is pushed down. 1:1 is off. |
| Range | 0 – 60 dB | 40 dB | Maximum attenuation the expander may apply. |
| Attack | 1 – 200 ms | 10 ms | How quickly expansion reacts when the level rises. |
| Release | 20 – 1000 ms | 150 ms | How quickly expansion returns after a loud passage. |
| Mix | 0 – 100 % | 100 % | Blend between dry input and expanded signal. |
| Bypass | on/off | off | Returns the dry signal. |

## Signal processing

- **Crossover.** Each channel runs two cascaded 2nd-order Butterworth
  low-passes (Linkwitz-Riley 4th order). The bands are
  `LP(low)`, `LP(high) - LP(low)` and `input - LP(high)`. These three signals
  sum back to the input exactly, so unity gain is a bit-exact pass-through and
  no reconstruction filter is needed.
- **Detectors.** One peak envelope per band, linked across channels so the
  stereo image is not pulled apart. Attack and release coefficients are
  derived from the sample rate in `prepareToPlay()`.
- **Gain law.** For a band below the threshold the gain is
  `(level - threshold) * (ratio - 1)`, clamped to `-range`. A 2 ms gain
  smoother removes zipper noise when the threshold or ratio moves.
- **Mixing.** The dry signal is blended with the band-gain-summed wet signal;
  host bypass uses the same path with a 20 ms crossfade, so the plugin stays
  click-free and latency-free.

Everything runs on fixed-size state: no allocation, locks or `std::function`
calls happen on the audio thread. Filter coefficients are recomputed once per
block, and `juce::ScopedNoDenormals` keeps silence from producing subnormals.

## Tests

`tests/ProcessorTest.cpp` drives the real `AudioProcessor` headlessly and
covers bit-exact unity gain, the 20 dB and 60 dB reduction cases, the range
cap, stereo-linked detection, mix, both bypass paths, mono, silence,
parameter text round-trips, state save/restore and the editor layout.
