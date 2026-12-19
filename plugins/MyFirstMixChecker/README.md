# MyFirstMixChecker — speaker simulation and mono/width monitor

A monitoring utility for the end of the chain. It answers the two questions a
mix has to survive outside the studio: does it still translate on a laptop, a
phone or a club PA, and does it hold up in mono?

The processor is transparent when no switch is engaged: profile `Full range`,
width `100 %`, trim `0 dB`, mono and invert off leave the buffer bit-exact.
There is no latency, so it can sit on a master bus next to a limiter.

## Parameters

| Parameter | Range | Default | What it does |
|-----------|-------|---------|--------------|
| Profile | Full range / Laptop / Phone / Auratone / Club / Car | Full range | Speaker simulation (high-pass, low-pass, low shelf) |
| Width | 0 – 200 % | 100 % | Mid/side side gain: 0 % is mono, 200 % doubles the side signal |
| Mono | on / off | off | Sums both channels to mono |
| Invert | on / off | off | Flips the polarity of both channels |
| Trim | -24 – +12 dB | 0 dB | Output level |
| Bypass | on / off | off | Passes the input through |

## Speaker profiles

| Profile | High-pass | Low-pass | Low shelf |
|---------|-----------|----------|-----------|
| Full range | — | — | — |
| Laptop | 180 Hz | 12 kHz | — |
| Phone | 400 Hz | 3.5 kHz | — |
| Auratone | 90 Hz | 10 kHz | — |
| Club | 35 Hz | 18 kHz | +4 dB @ 90 Hz |
| Car | 60 Hz | 8 kHz | +6 dB @ 100 Hz |

The profiles are deliberately coarse. They are a check, not a model: the point
is to hear what disappears, not to reproduce a specific cabinet.

## Signal flow

```
in ──▶ width (mid/side) ──▶ mono fold ──▶ profile filters ──▶ trim ──▶ polarity ──▶ out
```

- Width and mono are smoothed over 20 ms, and bypass crossfades against the dry
  signal, so none of them click.
- A profile change crossfades between the previous filter chain and the new one
  over 20 ms. Both chains keep their own state, so the switch does not drop the
  filter history.
- All coefficients are built in `prepareToPlay()`. `processBlock()` only reads
  atomics and fixed-size state; it never allocates or locks.

## Tests

`tests/ProcessorTest.cpp` drives the real processor without a host:

- default settings are a bit-exact pass-through;
- width 0 collapses the side signal, width 200 adds exactly 6 dB of side;
- mono folds a left-only signal to both channels at -6 dB and nulls an
  out-of-phase signal;
- Phone and Laptop reject the frequencies they should and pass 1 kHz;
- trim and polarity behave exactly;
- both bypass routes pass the signal through;
- switching profiles while audio plays stays finite and bounded;
- state and value/text round-trips settle;
- the editor exposes every control without overlap at the minimum size.
