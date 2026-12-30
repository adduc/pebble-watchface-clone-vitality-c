# vitality-c

A pure-native-C port of the **Vitality** watchface for Emery (Pebble Time
2), built as the compute counterpart to the Alloy/JS recreation in
`../vitality-emery`. It carries the same once-per-minute redraw and the
same rolling-24h health reads (with redraw/query counters) and matches the
JS build's layout and fonts — Roboto Condensed Bold, Cuyabra Bold and
VecTerminus are compiled into the app as native `font` resources — so the
two implementations can be compared on work-per-minute, redraw counters
and emulator CPU usage.

## Building & running

```sh
pebble build                          # build for all targetPlatforms
pebble install --emulator emery       # install on the emery emulator
pebble install --phone <ip>           # install to a paired phone
```

## Target platforms

`targetPlatforms` in `package.json` controls which watches you build for. The
modern Pebble hardware is **emery** (Pebble Time 2), **gabbro** (Pebble Round
2), and **flint** (Pebble 2 Duo); the original Pebble platforms (aplite,
basalt, chalk, diorite) are included by default for backwards compatibility.

With `"flexible": true` beside it, `any` builds one binary for every display,
round and rectangular, in colour and in black and white, so the app also fills
the display of watches newer than the SDK. Lay out from the window bounds rather
than from a display size, use `PBL_IF_ROUND_ELSE()` and `COLOR_FALLBACK()` in
code that runs rather than `#if defined(PBL_ROUND)`, and ask
`platform_has_feature()` for what a watch has. An entry such as `rect~color`
narrows the binary down to those displays. Run `pebble doctor` to find what ties
the source to one display.

## Project layout

```
src/c/           C source for the watchapp
src/pkjs/        PebbleKit JS (phone-side) source, if any
worker_src/c/    Background worker source, if any
resources/       Images, fonts, and other bundled resources
package.json     Project metadata (UUID, platforms, resources, message keys)
wscript          Build rules — usually no need to edit
```

By default this project is configured as a watchapp. To make it a watchface,
set `pebble.watchapp.watchface` to `true` in `package.json`.

## Settings

The C build carries the same settings surface as the JS build, using the
native watchface pattern the original Vitality shipped: the phone side runs
a bundled PebbleKit JS app (`src/pkjs`, the same Clay schema as
`../vitality-emery`), which the Pebble phone app shows when the user opens
the watchface's settings (the `configurable` capability). Saved values are
sent to the watch as an AppMessage; `src/c/vitality-c.c` receives them via
`app_message_register_inbox_received` and keeps them in persistent storage
with the `persist_*` API — the native counterpart of the JS build's
`localStorage`. The phone-side bundle (`pebble-js-app.js`) is compiled into
the .pbw by the same build, so installing the watchface installs its
settings page.

Configurable options (defaults in parentheses):

- Ten 0xRRGGBB colors, one picker per drawn element: header background
  (000000), body background (0055AA), time (FFFFFF), date (00AAFF), health
  text (FFFFFF), icons & battery (FFFFFF), battery gauge track (7FAAD4),
  progress fill (0055AA), progress track (00AAFF), average marker (FFFFFF).
  The gauge track used to be a 50/50 icon+background blend; it is now its
  own slot so every color on screen maps 1:1 to a setting.
- Language for the date's day/month names (English), date format
  ("DayName, Month Day"), leading-zero hour (off), 12-hour time (off),
  vibration on Bluetooth disconnect (off).
- The three health lines, each chosen from Steps / Distance / Calories /
  Sleep / Deep Sleep / Active Time (steps, distance, calories by default).
- Daily step goal for the progress bar (10000; 0 uses the daily step
  average as the target).
- A "Reset all settings to defaults on save" toggle: when on, the
  phone-side page replaces every value with its default before sending
  (the toggle key is stripped from the message, so it reads as off the
  next time the page opens).

Health reads are a union per redraw: the bar always queries steps and the
average, and each configured line queries only the metrics it needs, so the
default configuration still costs 1 redraw + 5 queries per minute (the JS
build's 6, minus the duplicate steps read).

Note: the native SDK exposes no 12/24-hour clock preference, so unlike the
JS build (which follows `watch.hour12`) the C build offers an explicit
"12-hour time" toggle. When on, the hour wraps to 1-12 (no AM/PM suffix,
matching the JS rendering); when off the clock is 24-hour.

## Measuring CPU effort (emulator)

The watchface runs inside the `qemu-pebble` emulator process, so its CPU
effort can be sampled from the host: read `utime`+`stime` (the 14th and
15th fields of `/proc/<pid>/stat`, in 100 Hz ticks) for
`pgrep -x qemu-pebble` before and after a fixed window and divide by 100.

```sh
pid=$(pgrep -x qemu-pebble)
# read ticks, sleep 180, read again: CPU-seconds = delta / 100
```

Two 180-second windows per build, run in opposite order to cancel drift:

| Build        | Round 1 | Round 2 | Avg / 180 s  |
|--------------|---------|---------|--------------|
| JS (Alloy)   | 12.35 s | 12.34 s | 12.35 CPU-s  |
| C (native)   | 10.16 s | 10.19 s | 10.18 CPU-s  |

About 10 s is shared QEMU overhead (idle loop, framebuffer, emulated
firmware) and cancels out. The ~2.2 CPU-s delta per 3 minutes (~21%,
≈0.7 s of extra emulated CPU per minute-redraw) is the app-compute
difference: Moddable XS interpreting the JS health reads, formatting and
draw calls, versus the same work done by natively emulated ARM code.

This complements the deterministic counters (JS: 1 redraw + 6 health
queries per minute; C: 1 redraw + 5 queries): the work per minute is the
same, but the JS build pays a VM-interpreter premium for doing it. Caveat:
this is host CPU *emulating* the watch, not watch battery current. On real
hardware the Moddable runtime runs on-watch (it is bundled in the JS
.pbw), so the relative delta carries over — but e-paper refresh and the
BLE radio still dominate, so the battery impact stays small.

## Documentation

Full SDK docs, tutorials, and API reference: <https://developer.repebble.com>
