# ngen_audio

> - **Template:** v1
> - **Area:** the ngen audio package: output device, mixer, buses and streaming
> - **Design:** none · **Technical:** [audio](../technical/audio.md)

ngen_audio plays music and sound effects for smaller games. A miniaudio backend drives the
platform's output (WASAPI, Core Audio, AAudio); a fake backend lets the mixing logic be tested
without audio hardware. It is the module `audio/`, and needs `core/` alone.

## Specs

- [Mixer](mixer.md): voices, buses and the master at 48 kHz, and the command and event queues
  between the game and audio threads.
- [Worker](worker.md): the module's background thread, running load jobs and refilling streams.
- [Sound bank](bank.md): banks of sounds loaded in the background from the caller's bytes, within
  a memory budget.
- [Audio device](device.md): the public `AudioDevice`, its output backends, and `update()`.
- [First sounds example](example.md): a console program playing music and a sound effect.

## Not yet planned

### Later

- Move `Vec3` and `Listener` to a shared ngen maths library once one exists (Mixer).
- Audio on Android (change to `audio-device`): build `ngen_audio` with the NDK and play a sound on a phone, fixing what doesn't
  compile, link or play. Nothing builds it for Android yet, though a game that adds the root there gets it by default. A game
  that wants the renderer without audio must still be able to leave it out; from Audio in the repository item D1.
- Android and iOS: AAudio latency, the iOS audio session and its interruptions (Audio device).
