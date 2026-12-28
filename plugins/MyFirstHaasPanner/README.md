# MyFirstHaasPanner — precedence-effect stereo panner

Delays one channel by a few milliseconds so a mono (or narrow) source sits
off-centre without a level change. This is the Haas effect: the ear localises
towards the first arrival, so the delayed channel is heard as the "far" side
while both channels keep their level. Small delays read as width, longer ones
read as a second source.

Useful for placing mono sources (vocal, snare, guitar) in the stereo field while
keeping the mix mono-compatible enough for club and phone playback, or for
widening a narrow synth pad.

## Parameters

| ID | Name | Range | Default | Meaning |
|----|------|-------|---------|---------|
| `delay` | Delay | 0.5 – 30 ms | 12 ms | Inter-channel delay applied to the chosen side |
| `side` | Delayed Side | Left / Right | Right | Which channel carries the precedence cue |
| `mix` | Mix | 0 – 100 % | 50 % | Blend between the untouched channel and the delayed copy |
| `bypass` | Bypass | on / off | off | Crossfades to the untouched input |

## Signal processing

- One stereo delay line (`waives::dsp::DelayLine`) fed with the raw input. The
  selected channel is mixed between its dry sample and the delayed tap; the other
  channel is never touched, so it stays bit-exact.
- Delay time is smoothed over 20 ms (`juce::SmoothedValue`) so automating it
  glides instead of clicking. The fractional read position is linearly
  interpolated by the shared delay line.
- At 0 % mix, or when the buffer is mono, the plugin only keeps the delay line
  fed and leaves the samples untouched: the output is bit-exact dry.
- Bypass (parameter or host) ramps the mix to zero over 20 ms. The plugin has no
  latency of its own, so no delay compensation is required.
- No allocation, locks or `std::function` calls in `processBlock()`; the delay
  line is sized in `prepareToPlay()` for 30 ms at 192 kHz.
