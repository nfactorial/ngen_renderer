# First sounds example — Spec

> - **Template:** v1 · **ID:** audio-example
> - **Status:** built
> - **Blocked by:** [Audio device](device.md)
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: none · Inputs: none

## Goal

A console program that shows ngen_audio working: looping streamed music that can circle the
listener, with a sound effect played on each key press. It is the first milestone's check, run on Windows and macOS.

## Scope

**In:** reading two files the user names, one bank, key handling in the console, quitting cleanly.
**Out (non-goals):** a window, graphics, settings, bundled audio files.

## Constraints and key decisions

- Usage: `first_sounds <music.ogg> <effect.wav>`. The example reads both files into memory itself;
  the music is a looping streamed entry on bus `Music`, the effect a resident entry on bus `SFX`
  with `maxConcurrent` 8 and `StopOldest`.
- The music starts playing once the bank is `Ready`; the example calls `update()` while it waits.
- The music plays spatial with the default distances (`minDistance` 1, `maxDistance` 50) at
  (0, 0, −r), the default listener at the origin; r starts at 1, so it sounds as a centred,
  unattenuated sound.
- Keys: space plays the effect; `m` mutes the music bus by setting its volume to 0 and unmutes it by
  setting it to 1; `o` starts and stops the orbit; `+` (or `=`) and `-` multiply r by 1.25 and 0.8,
  clamped to [1, 40]; `q` quits. Keys are read without Enter: `_kbhit`/`_getch` on Windows, raw
  `termios` mode on macOS, restored on exit. At start it prints a line naming the keys.
- While orbiting, each loop sets the music's position to (r · sin θ, 0, −r · cos θ),
  θ = 2π · t / 8 s with t the time spent orbiting, which advances only while orbiting; stopped, it
  stays where it is and θ is kept. A radius key applies at once, while orbiting or not.
- It calls `update()` about every 10 ms and prints message-sink output to stderr.
- It exits with a non-zero status and a message for a missing file or a failed load. A file that
  can't be opened counts as missing; an empty file fails at bank load.
- The `first_sounds` target is built behind `NGEN_BUILD_EXAMPLES` and its command-line tests only when
  `NGEN_BUILD_TESTS` is on as well; the [build](../../../documents/specs/build.md) says when each is on.

## Modules and interfaces

### first_sounds  (audio/examples/first_sounds/main.cpp)

The example program; it owns its file bytes for the device's lifetime.

**Acceptance:**
- Run with no arguments, it prints its usage and exits non-zero.
- Run with a missing file, it names the file and exits non-zero.

## Tunables

Compile-time constants in `audio/examples/first_sounds/main.cpp`.

| Knob | Range | Default | Final |
|---|---|---|---|
| `kOrbitPeriodSeconds` | 2–20 s | 8 | 8 |
| `kRadiusStep` | 1.1–2 | 1.25 | 1.25 |
