# vitality-c

![Vitality watchface on Emery](screenshot.png)

A pure-native-C replica of the **Vitality** watchface for **Pebble Time 2**
(Emery, 200×228). It is the compute counterpart to the Alloy/JS build in
`../pebble-watchface-clone-vitality-js`: same layout, fonts and once-per-minute
redraw, but the watch logic is native ARM C instead of Moddable JS. Fonts
(Roboto Condensed Bold, Cuyabra Bold, VecTerminus) are compiled in as native
`font` resources.

## Build & run

```sh
pebble build
pebble install --emulator emery   # emulator
pebble install --phone <ip>       # paired phone / watch
npm test                          # host-side settings unit tests
```

Emulator health/battery can be injected with `pebble emu-steps`,
`emu-distance`, `emu-calories`, `emu-battery`, etc.

## Settings

Same surface as the JS build, delivered through a bundled Clay settings page
(`src/pkjs`) and stored with the `persist_*` API:

- Ten 0xRRGGBB colors, one picker per drawn element (header, body, time, date,
  health text, icons & battery, battery gauge track, progress fill, progress
  track, average marker).
- Language, date format, leading-zero hour, BT-disconnect vibration.
  The 12/24-hour display follows the watch's own clock preference
  (`clock_is_24h_style()`), so there is no 12-hour setting.
- Three configurable health lines (Steps / Distance / Calories / Sleep / Deep
  Sleep / Active Time).
- Daily step goal for the progress bar (0 = use the daily average).
- "Reset to defaults on save" toggle.

Health reads are a union per redraw: 1 redraw + 5 queries per minute at the
default configuration.

## CPU effort

Sampled from the host (`utime`+`stime` of `qemu-pebble` over 180 s windows):
JS ≈ 12.35 CPU-s vs C ≈ 10.18 CPU-s per 3 minutes. The ~2.2 s delta is the
Moddable XS interpreter premium; work per minute is otherwise identical.

## Credit

Original Vitality by Elijah Kang (@zameryth). Cuyabra Bold (c) Néstor Jairo
Delgado Giraldo, SIL OFL 1.1.

## AI assistance

This replica was generated with the assistance of the **Pi Coding Agent**
(model `qwen4-35b-a3b`, served via Radiance).
