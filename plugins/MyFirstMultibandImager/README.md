# MyFirstMultibandImager — three-band stereo width with adjustable crossovers

Splits the stereo signal into low, mid and high bands and applies an
independent mid/side width to each one. A typical use is a wide, mono-safe
low end (low width at 0 %), a neutral mid and an open top (high width above
100 %). Because each band is widened around its own centre, the mono sum of
the signal never changes — only the side content does.

## Parameters

| Parameter | Range | Default | Meaning |
|-----------|-------|---------|---------|
| Low Width | 0 – 200 % | 100 % | Side gain of the low band. 0 % is mono, 100 % neutral. |
| Mid Width | 0 – 200 % | 100 % | Side gain of the mid band. |
| High Width | 0 – 200 % | 100 % | Side gain of the high band. |
| Low Crossover | 40 – 500 Hz | 120 Hz | Upper edge of the low band. |
| High Crossover | 800 Hz – 12 kHz | 2.5 kHz | Lower edge of the high band. |
| Output | −24 – +24 dB | 0 dB | Gain after widening. |
| Mix | 0 – 100 % | 100 % | Dry/wet blend. |
| Bypass | on/off | off | Returns the dry input. |

Widths and the output gain are smoothed over 20 ms, so moving a control
ramps instead of stepping.

## Signal processing

Width only affects the side signal, so the split runs on `(L - R) / 2` once
instead of on both channels:

```
low  = LP4(lowCrossover)  * side
rest = HP4(lowCrossover)  * side
mid  = LP4(highCrossover) * rest
high = HP4(highCrossover) * rest
```

The crossovers are Linkwitz-Riley 4th order (two cascaded Butterworth
sections), so the bands meet at -6 dB and roll off at 24 dB/oct. Each half of
an LR4 split sums to a 2nd-order allpass, and the low band is aligned through
the high crossover's allpass so the three bands add up with a flat magnitude.
The remaining allpass phase around the crossovers is inaudible on its own; the
neutral setting is transparent in level and the bands stay steeply separated.

Each band is widened by scaling its side content relative to itself:

```
side' = low * lowWidth + mid * midWidth + high * highWidth
L' = midSignal + side',  R' = midSignal - side'
```

The mono sum is untouched. Biquad coefficients are refreshed every 32 samples
when a crossover moves; all filter state is reset in `prepareToPlay()`, so
`processBlock()` never allocates. The plugin has zero latency, so the host
bypass crossfades to the dry signal without delay compensation.

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target MyFirstMultibandImager_VST3 MyFirstMultibandImagerTests
ctest --test-dir build --no-tests=error --output-on-failure
```
