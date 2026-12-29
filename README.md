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

A two-bar demo is loaded the first time. After that the Cardputer starts with
whatever you were last working on. Press **space**.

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
| `fn` + `d` | Load the demo (replaces the current loop) |
| `fn` + `s` | Save / load loops |
| `` ` `` | On-screen help (press again for page 2) |

`ctrl` works the same as `fn` in every shortcut.

## Copy and paste

| Keys | Action |
|---|---|
| `shift` + `,` `/` | Select steps (`` ` `` clears the selection) |
| `ctrl` + `a` | Select the whole track |
| `ctrl` + `c` | Copy the selection, or the whole bar if nothing is selected |
| `ctrl` + `x` | Cut, the same way |
| `ctrl` + `v` | Paste, replacing what is there |

The cursor lands after what you copied or pasted, so `ctrl`+`c`, `ctrl`+`v`
repeats it, and more `ctrl`+`v` keeps going. A copied bar always pastes onto a
whole bar. Bass and lead can paste into each other; drum patterns stay on the
drum track. While steps are selected, `;` `.` transposes them and `del` erases
them.

## Undo

`ctrl` + `z` undoes and `ctrl` + `y` redoes, up to 32 steps. This covers every
change to the loop, including paste, clear, tempo and sound settings, and
loading a slot. Holding a key counts as one step, and so does everything
recorded during one pass of the loop. It does not bring back an erased or
overwritten slot, and the history is lost at power-off.

## Saving loops

`fn` + `s` opens 8 slots. Choose one with `1`–`8` or `;` `.`, then:

| Keys | Action |
|---|---|
| `s` | Save the current loop here |
| `enter` | Load this slot |
| `n` | Start a new, empty loop |
| `del` | Erase this slot |
| `` ` `` | Back |

Anything that would lose work asks you to press the key again.

The current loop is also autosaved, but only while stopped (writing flash can
disturb the audio), so press **space** before switching off. Saves live on the
internal flash and survive firmware uploads.

## Getting MIDI onto the computer

With the Cardputer plugged in:

```sh
~/.platformio/penv/bin/python tools/synthputer.py midi my-loop.mid
```

Import the file into BandLab or any DAW. It holds one pass of the loop, with
drums on channel 10 using General MIDI note numbers.

The same script has `status` (audio load and dropouts) and `screenshot`.

## Not yet

There is no SD card export, USB MIDI device mode, mic sampling or external
knobs.

## Layout

- `lib/core` — synth, looper, save format, MIDI writer and key handling; no hardware dependencies
- `src` — Cardputer audio task, keyboard, flash storage, screen and USB serial
- `test` — host tests
