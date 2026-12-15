# MyFirstCenterExtractor — bass-preserving centre extractor / vocal remover

MyFirstCenterExtractor removes the correlated centre of a stereo mix while
keeping the low end intact. It is useful for karaoke, vocal removal, remixing
and checking how much of a mix sits in the centre.

## Parameters

| Parameter | Range | Default | Description |
|-----------|-------|---------|-------------|
| Amount | 0–100 % | 100 % | How much of the centre signal above the bass frequency is removed. |
| Bass Preserve | 20–1000 Hz | 120 Hz | Centre content below this frequency is kept, so kick and bass do not disappear. |
| Width | 0–200 % | 100 % | Stereo width after extraction. 0 % folds to mono; 200 % doubles the side signal. |
| Output | −24…+24 dB | 0 dB | Output gain. |
| Mix | 0–100 % | 100 % | Dry/wet blend. |
| Bypass | on/off | off | Passes the input through unchanged. |

## Signal processing

For a stereo input `L` / `R`:

1. The centre estimate is `M = 0.5 (L + R)`.
2. A Butterworth low-pass at the **Bass Preserve** frequency produces `M_low`.
   Subtracting it leaves the centre content above the bass: `M_high = M − M_low`.
3. The extracted output is `L' = L − amount·M_high` and
   `R' = R − amount·M_high`. At 100 % the centre above the bass cancels,
   while content below the bass stays because `M_high` is near zero there.
4. The remaining side signal is folded back with the **Width** control:
   `L'' = M' + width·S'`, `R'' = M' − width·S'`.
5. **Output** gain and **Mix** are applied last.

A pure side signal (`R = −L`) has `M = 0`, so it passes through unchanged at
any Amount setting. A mono input has no side component, so centre removal is
skipped and only Output and Mix apply.

The low-pass coefficients are recalculated every 32 samples and all parameters
are smoothed over 20 ms, so automation does not click. The processor allocates
nothing in `processBlock()`.

## Tips

- Start with Amount at 100 % and raise Bass Preserve until the low end is
  balanced. 100–200 Hz is a good starting point.
- Lower Amount to 40–70 % to reduce a vocal without removing it completely.
- Width below 100 % can make the extracted result less hollow.
- Centre removal is phase based: reverb and stereo-delayed vocals often
  survive, and a perfectly centred mono mix can disappear entirely. That is
  expected behaviour, not a bug.
