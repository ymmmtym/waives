# MyFirstTransformer — iron output-transformer colouration

An output transformer adds weight, a soft top end and a little harmonic
saturation, and every transformer type does it slightly differently. This plugin
models the audible parts of that behaviour without an impulse response: a
saturating core, a low-frequency resonance and the high roll-off of the leakage
inductance.

It is meant for the mix bus or for a group where the source should sound
"bigger and slightly thicker" rather than "distorted". Small Drive settings add
glue; large settings turn it into a distortion box.

## Parameters

| Parameter | Range | Default | What it does |
|-----------|-------|---------|--------------|
| Drive | 0 … 24 dB | 6 dB | Gain into the core curve. Everything else follows from how hard this pushes. |
| Character | 0 … 100 % | 30 % | Harmonic balance. 0 % is a symmetric `tanh` (odd harmonics only). 100 % is a biased curve with a strong second harmonic. |
| Weight | 0 … 12 dB | 0 dB | Low shelf at 45 Hz, the core resonance. This is the "iron" in the sound. |
| Damping | 0 … 100 % | 20 % | Second-order low-pass from 20 kHz (0 %) down to 2 kHz (100 %). Models the leakage inductance that dulls the top. |
| Mix | 0 … 100 % | 100 % | Parallel blend against the dry input. |
| Output | −24 … +12 dB | 0 dB | Output trim after the mix. |
| Bypass | on / off | off | Fades to the dry input over 20 ms. |

## Signal path

```
in ──> Drive ──> asymmetric core curve ──> DC blocker (8 Hz)
                                                  │
                                    Weight (45 Hz low shelf)
                                                  │
                                    Damping (2 kHz … 20 kHz LPF)
                                                  │
                     dry × (1 − Mix) + wet × Mix × Output ──> out
```

* **Core curve.** Symmetric `tanh(x)` supplies the odd harmonics. The biased
  curve `(tanh(x + 0.4) − tanh(0.4)) / (1 − tanh²(0.4))` shifts the waveform so
  the positive half compresses first, which is what produces even harmonics.
  Both curves are normalised to unity slope at zero, so Character changes the
  harmonic balance and not the level.
* **DC blocker.** The biased curve is not symmetric and leaves an offset; a
  one-pole high-pass at 8 Hz removes it, which keeps the following stages from
  losing headroom.
* **Weight and Damping** are RBJ biquads from `shared/WaivesDsp.h`. Their
  coefficients are recomputed every 32 samples from the smoothed parameter
  values, and the DC blocker coefficient is built in `prepareToPlay()`.

## Latency and real time

* No look-ahead, so the plugin reports zero latency and needs no bypass delay
  compensation.
* `processBlock()` allocates nothing, takes no locks and calls no `std::function`.
  All state lives in fixed-size members; the per-sample work is one `tanh` per
  channel plus two biquads.
* Every parameter is smoothed over 20 ms, so moving a knob does not click.
* Mid/side is untouched: the two channels are processed independently with
  identical settings, so the stereo image stays where it was.

## Tests

`tests/ProcessorTest.cpp` runs the real processor headlessly and checks:

* zero reported latency;
* bit-exact pass-through at Mix 0 % and through `processBlockBypassed()`;
* unity gain for small signals with the curve undriven;
* Character actually moves the second harmonic (and the third harmonic survives
  at the same time);
* Weight lifts 40 Hz, Damping attenuates 9 kHz;
* the DC blocker removes the offset of the biased curve;
* extreme settings stay finite and bounded, and a mono layout works.

```bash
cmake --build build --target MyFirstTransformerTests
ctest --test-dir build --no-tests=error --output-on-failure -R MyFirstTransformerTests
```
