# MyFirstDucker — sidechain ducker with hold, attack and release

A ducker pulls one signal down whenever a second, key signal plays. Use it to
tuck a music bed under narration, to dip a bass part on every kick, or to make
room for a vocal without a full compressor.

The detector is driven by an optional sidechain input bus. When the host has no
sidechain wired the plugin falls back to the main input, so it still works as a
plain downward compressor in hosts or sessions that cannot route a key.

## Parameters

| Parameter | Range | Default | What it does |
|-----------|-------|---------|--------------|
| Threshold | -60 … 0 dB | -30 dB | Key level where ducking starts. |
| Depth | 0 … 60 dB | 12 dB | Maximum attenuation applied to the main signal. |
| Attack | 0.1 … 200 ms | 5 ms | How quickly the ducking reaches its target. |
| Release | 5 … 2000 ms | 250 ms | How quickly the signal returns after the key falls. |
| Hold | 0 … 500 ms | 40 ms | Time the ducking is held before the release starts. |
| Bypass | on / off | off | Passes the main signal through untouched. |

All parameters are smoothed or ramped, so moving a control while audio plays
does not click.

## Signal flow

1. The detector takes the **peak of the key bus** (sidechain when enabled,
   otherwise the main input), linked across channels so both output channels
   always receive the same gain.
2. The key level is compared with the threshold. Above it the target gain is
   `-min(depth, level - threshold)`, i.e. 1:1 ducking capped by Depth; below it
   the target is unity.
3. The target is followed with a one-pole envelope: Attack when more ducking is
   needed, Hold to keep the current reduction, Release to return to unity.
4. The resulting gain multiplies the main signal. The plugin reports **zero
   latency**, so it stays sample-aligned with the rest of the session.

## Implementation notes

- Everything runs in `processBlock()` without allocation: the envelope is two
  floats of state and the sidechain buffer is a view of the host block.
- The time constants are recalculated once per block, not per sample.
- The sidechain bus is declared disabled by default so a track without a key
  input loads without a second input.
- Gain reduction is published through an atomic peak that the editor reads
  once per timer tick; the audio thread never touches the UI.
