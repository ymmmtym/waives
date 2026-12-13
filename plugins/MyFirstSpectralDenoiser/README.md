# MyFirstSpectralDenoiser — STFT noise reduction with a learned noise profile

Broadband hiss, hum-free room tone and fan noise are stationary enough to be
described once and then subtracted. This plugin records the average amplitude of
every FFT bin while you play the noise, then attenuates each bin by how much of
it looks like that learned floor. It is the tool you reach for before a gate:
a gate only closes between phrases, a spectral denoiser works while the signal
is playing.

## How to use it

1. Select a passage that contains **only** the noise (room tone, hiss, no
   instrument) and loop it.
2. Enable **Learn noise** and let it play for a second or two. The signal is not
   processed while learning, so you hear exactly what is being profiled.
3. Switch **Learn noise** off. The plugin now subtracts the profile.
4. Raise **Sensitivity** if some hiss remains, lower it if the tail of the sound
   starts to sound hollow. **Amount** controls how aggressively the estimated
   floor is removed; back it off if cymbals or breath start to "swim".
5. **Reset profile** forgets the profile (for example after loading a different
   take).

The profile is kept across sample-rate changes but is not stored in the session;
learn again after reloading the plugin.

## Parameters

| ID | Name | Range | Default | Meaning |
|----|------|-------|---------|---------|
| `amount` | Amount | 0 – 100 % | 70 % | Over-subtraction factor applied to the learned floor (0 – 2×). |
| `sensitivity` | Sensitivity | −18 – +18 dB | 0 dB | Scales the learned noise estimate before subtraction. |
| `smoothing` | Smoothing | 0 – 100 % | 50 % | Time constant (10 – 400 ms) for a bin to reopen after the sound stops. |
| `mix` | Mix | 0 – 100 % | 100 % | Delayed dry / denoised blend. |
| `learn` | Learn Noise | on / off | off | While on, the profile is updated and the signal passes through. |
| `bypass` | Bypass | on / off | off | Latency-aligned passthrough. |

## Signal processing

- 1024-point real FFT, hop 256 (75 % overlap), Hann analysis and synthesis
  windows. The window power is computed in `prepare()` rather than hard-coded,
  so changing the window or hop cannot silently shift the level.
- Reported latency is one full frame (1024 samples). The dry path runs through a
  1024-sample ring buffer so mix and bypass stay aligned with the host's latency
  compensation; `processBlockBypassed()` is overridden for the same reason.
- Per bin, the learned noise amplitude `N` and the observed magnitude `S` give a
  Wiener-style gain `sqrt(max(0, 1 - k·N²/S²))`, where `k` is the
  over-subtraction factor from **Amount**. `S²` is a decision-directed estimate
  (60 % previous frame, 40 % current) so a single quiet frame cannot open a hole
  in the residual.
- Gains are smoothed across three neighbouring bins, then over time with a 5 ms
  attack and a release set by **Smoothing**, and finally clamped to −30 dB. The
  frequency smoothing and the gain floor are what keep the residual from
  "chirping".
- Learning uses a one-pole average per bin (`rate = 0.05` per hop, ≈ 110 ms time
  constant at 48 kHz).
- Everything (FFT buffers, profile, gain arrays, dry ring) is allocated in
  `prepare()`. `processSample()` performs arithmetic only, and the profile reset
  requested from the editor is handed over through an atomic flag, so
  `processBlock()` never allocates, locks or calls `std::function`.
