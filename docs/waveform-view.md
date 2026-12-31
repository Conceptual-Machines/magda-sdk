# Waveform view

`core/magda/sdk/waveview/`. The state and gestures of a zoomable waveform pane, drawn as a display
list (docs/display-list.md). Positions are source seconds: a sample's own time, not the timeline.

## Sources

A `WaveformSource` answers the loudest absolute sample over a range. `BufferWaveformSource` reads
one channel of samples exactly; `PeakDataWaveformSource` reads stored peaks (docs/peaks.md), whose
64-sample buckets show as steps when zoomed far in. The caller keeps the source alive.

## State

| Call | Purpose |
|---|---|
| `setSize(w, h)` | The pane, chrome included. Zoom never goes below fitting the whole source. |
| `setSource(source, seconds)` | Fits the source to the width and scrolls home. |
| `setGain(g)` | Scales the drawn peaks. |
| `setMarkers(m)` / `markers()` | Start and end, which can be hidden, and the loop region with its on flag. |
| `setPlayhead(s)` | Drawn while above zero. |
| `setChrome(c)` | Optional bands, both off by default: a time ruler above the wave (18 px, in seconds or samples) and a zoom/scroll bar below it (10 px). |
| `overRuler(p)` | Whether a pointer is over the ruler, for a host that puts a menu there. |
| `secondsToPixel`, `pixelToSeconds` | Pane mapping. A time draws no further right than the last column, so an end marker stays visible; a pixel reads back inside the source. |

Zoom is pixels per second, from the fit to `kMaxPixelsPerSample` (8) times the sample rate.

## Gestures

| Gesture | Effect |
|---|---|
| Alt-drag or middle-drag | Scrolls. |
| Cmd-drag | Zooms about the press: up zooms in, on a log scale whose step grows with the zoom and eases off past 80 pixels. |
| `zoomBy(factor, x)` | Wheel zoom about `x`. |
| `showRange(start, end)` | Fits a region to the width, for a host that opens on part of the source. Past a zoom limit the region is centred. |
| Drag a marker (5 px) | Moves it in whole samples; the end marker wins over the start, the start over the loop markers. With `setLoopMarkersFirst(true)` the loop end and start win over both. |
| Drag the loop bar (top 8 px) | Moves the loop region whole, by whole samples, kept inside the source. |
| Shift-click | Places the loop start. |
| Drag on the ruler | Zooms as Cmd-drag does. |
| Drag the scroll bar's thumb | Scrolls. A press on the track centres the thumb there first. |
| Drag a thumb edge (4 px) | Zooms, keeping the other edge's time in place. |

A response says whether to repaint and whether a marker moved; `cursor(pointer)` names the
pointer.

## Frame

Clipped to the pane: the mirrored peak per pixel column (filled at 0.3 alpha, outlined at 0.5 px),
the loop region and its bar, the start and end markers, the loop markers and the playhead, as
`waveform`, `loopRegion`, `markerStart`, `markerEnd` and `playhead`, all between the chrome's
bands. The ruler is a `surface` strip with a `border` rule, `textDim` ticks on a 1-2-5 step at
least 80 px apart, and labels on the major ones; the scroll bar is a `border` track with an
`accent` thumb.

## Goldens

`tests/golden/waveform-view/scenarios.json` lists cases over a synthesised burst (optionally read
through PeakData) with markers and events; `tests/test_waveform_view_golden.cpp` checks them
natively and `hosts/canvas/check.mjs` through the wasm build.
