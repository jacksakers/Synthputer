# Synthputer

A pocket synth and looper for the M5Stack Cardputer ADV: three tracks (synth
drums, bass, lead), live playing over a loop, step editing and MIDI export.
Uses the built-in speaker (or headphone jack), screen and keyboard only.

## Build and flash

```sh
pio run -t upload          # flashing replaces whatever firmware is on the device
pio test -e native         # host tests for the synth/looper core
```

If `pio` is not on your PATH, use `~/.platformio/penv/bin/pio`. If an upload
cannot connect, hold the G0 button while plugging in USB.

## Playing

A two-bar demo is loaded at boot. Press **space**.

| Keys | Action |
|---|---|
| `space` | Play / stop |
| `tab` | Arm record: notes played while looping are quantized into the loop |
| `1` `2` `3` | Drum / bass / lead track |
| `m` | Mute track |
| `a s d f g h j k` | Drum track: kick, snare, hat, open hat, clap, tom, rim, cowbell |
| `a`…`p` | Bass/lead: piano (`a s d` white keys, `w e t y u` black keys) |
| `z` `x` | Octave down / up |
| `,` `/` | Move step cursor (the arrow keys) |
| `;` `.` | Drums: choose lane. Bass/lead: change pitch |
| `enter` | Add or remove a note at the cursor |
| `'` | Cycle note length (bass/lead) |
| `fn` + arrows | Move notes to another step / lane; up and down jumps an octave |
| `del` | Erase the step |
| `fn` + `del` | Clear the track |
| `4` | Next sound (bass/lead) |
| `c` `v` | Filter cutoff (drums: tuning) |
| `b` `n` | Decay |
| `5` | Loop length: 1, 2, 4 bars (longer loops repeat what you have) |
| `6` | Metronome |
| `-` `=` | BPM (with `fn`: steps of 10) |
| `[` `]` | Swing |
| `9` `0` | Volume |
| `fn` + `e` | Export MIDI over USB |
| `fn` + `d` | Reload the demo |
| `` ` `` | On-screen help |

## Getting MIDI onto the computer

With the Cardputer plugged in:

```sh
~/.platformio/penv/bin/python tools/synthputer.py midi my-loop.mid
```

Import the file into BandLab or any DAW. It holds one pass of the loop, with
drums on channel 10 using General MIDI note numbers.

The same script has `status` (audio load and dropouts) and `screenshot`.

## Not yet

Loops are not saved across power cycles. There is no SD card export, USB MIDI
device mode, mic sampling or external knobs.

## Layout

- `lib/core` — synth, looper, MIDI writer and key handling; no hardware dependencies
- `src` — Cardputer audio task, keyboard, screen and USB serial
- `test` — host tests
