# MyFirstMultibandSaturator — three-band saturation with per-band drive

Splits the signal into low, mid and high bands with fourth-order Linkwitz-Riley
crossovers and saturates each band on its own. Driving only the mid band keeps
the bass tight and the cymbals clean; driving only the low band thickens the
kick without adding fizz; driving only the high band adds air and grit without
muddying the vocal.

Because the bands are split by subtraction (`mid = lowpass(x)`,
`rest = x - low`, `high = rest - mid`), the three bands always sum back to the
dry signal. With every drive at 0 dB the plugin is transparent and the
crossovers cannot colour the sound.

## Parameters

| Parameter | Range | Default | Notes |
|-----------|-------|---------|-------|
| Low Drive | 0 … 24 dB | 0 dB | Drive into the low band's shaper. 0 dB bypasses the shaper for that band. |
| Mid Drive | 0 … 24 dB | 4 dB | Drive into the mid band's shaper. |
| High Drive | 0 … 24 dB | 2 dB | Drive into the high band's shaper. |
| Low / Mid | 40 … 1000 Hz | 200 Hz | Low crossover frequency. |
| Mid / High | 800 … 12000 Hz | 2500 Hz | High crossover frequency, always kept at least 1.5× the low one. |
| Output | -18 … 18 dB | 0 dB | Trim after the dry/wet mix. |
| Mix | 0 … 100 % | 100 % | Blend between the dry signal and the saturated bands. |
| Bypass | on / off | off | Fades the wet path out and the trim back to unity. |

## Signal processing

- **Crossover.** Each split is a fourth-order Linkwitz-Riley filter, built from
  two identical Butterworth biquads (`waives::dsp::lowPass` with Q = 1/√2) in
  series. Coefficients are recalculated every 32 samples from smoothed
  crossover frequencies, so turning the crossover knob is click-free and the
  inner loop never runs trigonometry.
- **Saturation.** Each band is shaped with `tanh(g · x)`, where `g` is the drive
  in linear gain (0 … 24 dB). The curve is symmetric, so it adds only odd
  harmonics and no DC offset, and its output is bounded by ±1 per band. Below
  `g = 1.0005` (drive at 0 dB) the shaper is skipped entirely, which keeps that
  band bit-transparent and the band sum equal to the input.
- **Mix.** Dry and wet are crossfaded with `juce::SmoothedValue` over 20 ms, as
  are the three drives, the output trim and the crossovers. Bypass (parameter
  or host) drives the wet blend to zero and the trim to unity, so the dry
  signal comes out at its original level. There is no latency, so no delay
  compensation is needed.
- **Real-time safety.** All state is fixed size: two crossover filters with two
  biquad stages per channel and seven smoothers. `processBlock()` never
  allocates, locks or calls `std::function`.
- **Levels.** Because each band is bounded by ±1, the three saturated bands can
  sum above 0 dBFS when all three are driven hard. The Output trim is there to
  bring that back; the shaper itself never produces a NaN or an unbounded
  sample.

## Tests

`tests/ProcessorTest.cpp` runs the real `processBlock()` headlessly:

- 0 dB drive on every band, mix 0 %, and both bypass paths return the dry
  signal.
- A 60 Hz tone stays clean while a 10 kHz tone distorts when only the high band
  is driven, and the other way round for the low band — this proves the band
  separation.
- THD is measured for the mid band and is the same at 44.1 kHz and 96 kHz.
- Maximum drive stays finite and bounded; crossed crossover settings stay
  valid; mono sessions work; the state round-trips.
