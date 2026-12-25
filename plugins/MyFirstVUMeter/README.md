# MyFirstVUMeter — calibrated stereo VU meter with peak hold

A read-only metering plugin for gain staging. Audio passes through bit-exact
while each channel gets a classic VU reading and a sample-peak readout, so it
can sit on a track, bus or master without changing the sound.

## Why

A DAW's default meters show sample peaks, which say little about perceived
loudness. A VU meter integrates over a few hundred milliseconds and reads the
average level, which is what makes it useful for balancing a mix and for
setting a sensible operating level before a compressor or saturator. The
calibration control maps the digital scale to the analogue reference, so 0 VU
can stand for -18 dBFS (the usual broadcast/ITU reference), -14 dBFS or any
other target.

## Parameters

| Parameter | Range | Default | Meaning |
|-----------|-------|---------|---------|
| Calibration | -30.0 … -6.0 dBFS | -18.0 dBFS | The RMS level that reads 0 VU |

The meter scale runs from -20 VU to +3 VU, with the usual green / amber / red
zones. The peak marker holds for 1.5 s and then falls at 0.6 dB per display
frame. A sample peak above -1 dBFS turns the peak readout red.

## Signal processing

- **No audio processing.** `processBlock()` only reads the buffer, so the
  output is bit-identical to the input and the reported latency stays 0.
- **VU detector.** The squared input drives a one-pole average with a 300 ms
  integration time, then `20 log10 (rms) - calibration` gives the reading in
  VU units. Short transients therefore read much lower than a sample-peak
  meter, which is the point of a VU.
- **Peak detector.** The absolute sample maximum per block is merged into an
  atomic hold with a compare-and-exchange loop. Reading the hold clears it,
  which is what the editor's 30 Hz timer does.
- **Threading.** The audio thread writes only atomics and a small fixed array
  of detector state; the editor reads the atomics. Nothing allocates, locks or
  calls `std::function` inside `processBlock()`.
- **Bypass.** `processBlockBypassed()` keeps metering: a meter that goes dead
  when the host bypasses it cannot be used for comparison.

Mono tracks drive both meters so the second row is never stuck at -inf.
