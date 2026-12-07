# MyFirstMidSideEQ — independent shelving on the mid and side signals

Mid/side EQ for mastering and bus work. The left/right pair is encoded to
mid (`(L + R) / 2`) and side (`(L - R) / 2`), each signal gets its own low and
high shelf, and the result is decoded back to stereo. Boosting the mid low band
adds weight without widening the bass; trimming the side high band tames a
bright, wide reverb tail while the vocal stays put.

## Parameters

| Parameter | Range | Default | Description |
|-----------|-------|---------|-------------|
| Mid Low Gain | -15 … +15 dB | 0 dB | Low shelf gain on the mid signal |
| Mid Low Freq | 40 … 800 Hz | 120 Hz | Low shelf corner on the mid signal |
| Mid High Gain | -15 … +15 dB | 0 dB | High shelf gain on the mid signal |
| Mid High Freq | 1.5 … 16 kHz | 6 kHz | High shelf corner on the mid signal |
| Side Low Gain | -15 … +15 dB | 0 dB | Low shelf gain on the side signal |
| Side Low Freq | 40 … 800 Hz | 120 Hz | Low shelf corner on the side signal |
| Side High Gain | -15 … +15 dB | 0 dB | High shelf gain on the side signal |
| Side High Freq | 1.5 … 16 kHz | 6 kHz | High shelf corner on the side signal |
| Output | -24 … +24 dB | 0 dB | Output trim after the decode |
| Bypass | on/off | off | Crossfades to the dry input |

## Signal processing

- Encode: `M = (L + R) / 2`, `S = (L - R) / 2`; decode: `L = M + S`,
  `R = M - S`. The 1/2 scaling cancels exactly, so a flat setting is unity gain.
- Each of the four bands is a single RBJ shelf (`shared/WaivesDsp.h`) with a
  fixed 0.9 slope. One filter chain runs on the mid signal and one on the side
  signal, because the encode has already collapsed the channels.
- Gains are smoothed over 20 ms with `juce::SmoothedValue`; the coefficients are
  rebuilt every 32 samples so a knob move does not cost a trig call per sample.
- A band at 0 dB switches to the exact identity coefficients and drops its
  state, which keeps a flat setting bit-exact and stops a stale tail from
  leaking into the next setting. Moving a corner frequency resets the affected
  band for the same reason.
- Mono input has no side content, so only the mid chain runs. The plugin reports
  zero latency, so the bypass crossfade needs no delay compensation.
- Nothing allocates in `processBlock()`; the only buffers are the host's.
