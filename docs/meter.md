# Meter

`core/magda/sdk/meter/`. A level meter as pure state, and a painter that turns it into a
display list (docs/display-list.md).

## MeterModel

Up to two channels, as `LevelTap` publishes. Nothing reads a clock: the host passes the time
since the last frame, so a run is reproducible.

| Call | Purpose |
|---|---|
| `setTargets(gains)` / `setTargets(LevelTap::Levels)` | A new reading, peak only or peak and RMS. Clamped to `maxGain`; raises a peak at once; a reading over `clipGain` latches the clip flag. A missing channel reads as the first. |
| `advance(elapsedMs)` | Ballistics and peak hold. True when anything a painter draws moved. |
| `isIdle()` | Display silent and peaks at the floor: a host may stop its timer. |
| `resetPeaks()`, `clearClips()` | Drop peak holds and clip latches, or only the latches. |

Ballistics (`MeterBallistics`, MAGDA's values by default): the level rises at once
and falls 20 dB in 1.7 s, so one long advance equals several short ones. RMS follows a 65 ms time
constant both ways, which covers 99% of a step in 300 ms. A peak holds `1500` ms from when the
signal drops, then falls `48` dB per second until it meets the level. A displayed gain below `0.001`
snaps to silence. `MeterBallistics::follow` is the level half on its own, for a bar with no
peak.

`MeterScale` maps dB to a position as `((db - minDb) / (maxDb - minDb))^3`, from -60 to +6 dB.

## Painter

`paintMeter(model, layout, out)` draws a bar per channel (a `surface` track, a gradient fill of
`meterLow`, `meterMid` and `meterHigh` changing at -6 and 0 dB, a peak mark in the colour of its
level, and a `meterClip` mark at the end of the bar while the clip latch is set), over a `background` fill, with a 0 dB tick in `border` at half alpha. `MeterLayout`
picks vertical or horizontal, and for a vertical meter can pin 0 dB to a given y
(`zeroDbY`), remapping the scale on either side. Once a reading carried RMS, the
fill up to the RMS level is solid and the peak above it is at 45% alpha.

## Goldens

`tests/golden/meter/scenarios.json` lists cases (a layout and steps of `levels` and
`advanceMs`/`repeat`); each `<name>.json` beside it is the final frame at three decimals.
`tests/test_meter_golden.cpp` checks them natively, `hosts/canvas/check.mjs` through the wasm
build. `MAGDA_SDK_UPDATE_GOLDENS=1 magda_sdk_tests "[meter][golden]"` rewrites them.
