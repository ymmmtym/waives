# MyFirstOscilloscope — stereo waveform scope with a rising-edge trigger

A read-only oscilloscope for checking phase, polarity, clipping and the shape of
a signal in the context of the mix. Audio passes through bit-exact; the plugin
only watches.

## Display

- **Stereo** overlays the left (cyan) and right (amber) traces.
- **Left** / **Right** show a single channel.
- **Mid** shows `(L + R) / 2`, which makes mono compatibility visible: a wide
  sound collapses to a smaller trace, an out-of-phase sound collapses to a flat
  line.
- The trigger is a rising edge on the left channel. When no edge crosses the
  level in the first half of the window the scope free-runs instead of freezing.
- Dense material is drawn as a per-pixel min/max envelope; short windows are
  drawn as a plain polyline so individual samples stay visible.

## Parameters

| Parameter | Range | Default | Notes |
|-----------|-------|---------|-------|
| Timebase | 1 – 100 ms | 10 ms | Visible window; logarithmic around 10 ms. |
| Trigger | -1 – +1 | 0 | Rising-edge level on the left channel. |
| Channel | Stereo / Left / Right / Mid | Stereo | Which trace is drawn. |

The parameters only affect the display. They are saved with the session, so a
scope view survives a reopen.

## Signal processing

`Source/Oscilloscope.h` keeps two fixed ring buffers (32768 frames, 170 ms at
192 kHz) and a single atomic write counter. `push()` runs on the audio thread and
only copies samples and advances the counter: no allocation, locks, or
callbacks. `pull()` runs on the message thread, copies the newest window into a
separate display buffer and rotates it to the trigger crossing. A block longer
than the ring keeps its tail, so the newest audio always wins.

The processor reports zero latency and never modifies the buffer, including in
`processBlockBypassed()`, where it keeps capturing so the display stays alive.

## Tests

`tests/ProcessorTest.cpp` drives the real processor headlessly and checks
bit-exact pass-through, newest-window capture, channel separation, trigger
alignment, mono handling, ring overflow, bypass capture, the timebase mapping,
and state save/load.
