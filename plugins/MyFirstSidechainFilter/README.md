# MyFirstSidechainFilter — key-signal high pass and low pass

A compressor sounds better when it reacts to the part you want it to hear. This
plugin is an insert for the **key (sidechain) path**: it removes rumble and
kick from a key that should only follow a vocal, or removes cymbals from a key
that should only follow a bass. It does not compress anything itself — put it
before the key input of a compressor (or in the sidechain send of a ducker),
then use its two corners to aim the detector.

Because it is a plain insert, it also works as a band-limiting tool on audio:
for example a 300 Hz–3 kHz band on a radio-style voice, or a telephone effect.

## Parameters

| Parameter | Range | Default | Purpose |
|-----------|-------|---------|---------|
| High Pass | 20 Hz – 2 kHz | 80 Hz | Removes rumble, kick and plosives from the key. |
| High Pass Q | 0.5 – 4.0 | 0.71 | Resonance at the high pass corner. |
| Low Pass | 500 Hz – 20 kHz | 18 kHz | Removes cymbal, sibilance and noise bleed. |
| Low Pass Q | 0.5 – 4.0 | 0.71 | Resonance at the low pass corner. |
| Output | −24 – +24 dB | 0 dB | Trim on the filtered key, so a filter that removed energy does not make the compressor react less. |
| Bypass | on / off | off | Crossfades to the unfiltered input. |

Both corners are smoothed over 20 ms and their coefficients are recalculated
every 32 samples, so sweeping a corner while audio is running does not click.

## Signal processing

- Each channel runs one second-order RBJ high pass followed by one second-order
  RBJ low pass (`waives::dsp::highPass` / `lowPass` from `shared/WaivesDsp.h`).
  That is 12 dB/octave on each side.
- `Q` is the only shape control: at `Q` above 0.71 the corner peaks by roughly
  `20·log10(Q)` dB, which is what focuses a key on one instrument. Both filters
  are unity at the corner when `Q` is 0.71.
- Output trim is applied after filtering and only to the wet path, so bypass is
  a true pass-through.
- The editor draws the exact magnitude response of the two filters at the
  session sample rate, computed from the same coefficient functions the audio
  thread uses.
- Everything is allocation-free in `processBlock()`: two biquads per channel,
  no delay line, so the plugin reports zero latency and needs no bypass delay
  compensation.
