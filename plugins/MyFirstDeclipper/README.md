# MyFirstDeclipper — rebuilds the peaks of hard-clipped material

Hard clipping flattens every sample above the ceiling to the same value, so the
waveform loses the shape of its peaks and gains a bright, buzzy third harmonic.
MyFirstDeclipper detects those flat runs and replaces each one with a cubic
Hermite curve that joins the last good sample before the run to the first one
after it. The slopes come from the surrounding waveform, so a clipped sine gets
its round top back instead of a straight line.

Use it on mixes that were clipped at the master bus, on over-hot samples, or on
a limiter's output before further processing. It is a repair tool, not a
maximiser: it does not raise the level and it does not add harmonics.

## Parameters

| Parameter | Range | Default | Description |
|-----------|-------|---------|-------------|
| Threshold | −24 … 0 dB | −1.0 dB | Level at or above which a sample counts as clipped. Set it just under the ceiling the material was clipped at. |
| Restore | 0 … 100 % | 100 % | How much of the reconstructed peak replaces the flat top. 0 % is a bit-exact passthrough of the detected regions. |
| Output | −12 … +12 dB | 0 dB | Gain after restoration. Restored peaks can exceed the old ceiling, so this is where you pull them back down. |
| Mix | 0 … 100 % | 100 % | Blend between the delayed input and the restored signal. |
| Bypass | on / off | off | Fades to the delayed dry signal. |

## Signal processing

- The output carries **128 samples of latency** (2.7 ms at 48 kHz), reported to
  the host. The lookahead is what lets the processor see the end of a clipped
  run before it has to emit the samples inside it.
- Detection is a per-channel magnitude test against the threshold. A run is a
  maximal sequence of samples at or above it.
- Each run with a known sample on both sides is rebuilt with a cubic Hermite
  interpolation. The end points are the neighbouring unclipped samples and the
  tangents are their one-sample differences, so the curve leaves and rejoins the
  waveform with matching value and slope.
- A fit that changes sign or runs away is rejected and the original sample is
  kept. The result is clamped to ±4.0.
- Runs that reach the edge of the analysis window (the first block, or a run
  longer than the window) are passed through unchanged rather than guessed.
- Everything is done per channel, so a clipped left channel never touches a
  quiet right one.
- Blocks are split into fixed 512-sample chunks, and all buffers are allocated
  in `prepareToPlay()`; `processBlock()` does no allocation, locking or
  `std::function` calls.
- `processBlockBypassed()` fades to the **delayed** dry signal, so the track
  stays aligned while bypassed.
- `juce::ScopedNoDenormals` guards the block so a decaying tail cannot leave
  subnormal values in the output.
