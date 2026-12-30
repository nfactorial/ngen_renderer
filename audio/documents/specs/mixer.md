# Mixer — Spec

> - **Template:** v1 · **ID:** audio-mixer
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: [audio](../technical/audio.md) · Inputs: none

## Goal

The mixer turns its voices into one block of 48 kHz interleaved stereo float output at a time. It
owns the voice slots, the buses and the master bus, and the two lock-free queues between the game
thread and the audio thread: commands in, events out. It has no device and no thread of its own:
whatever drives the output calls `render`, so the whole of its behaviour is testable by calling it
directly.

## Scope

**In:**
- Voice slots, voice stealing by priority, and each sound's limit on concurrent voices.
- Buses with their own volume, all feeding a master bus with its own volume.
- Volume, pitch and pan per voice, with volume changes ramped.
- Resident sounds (whole PCM in memory) and streamed sounds (read from a `StreamBuffer`).
- Spatial voices: distance attenuation and panning against one listener.
- The command queue (game thread → audio thread) and event queue (audio thread → game thread).
- `StreamBuffer`: the single-writer, single-reader ring of PCM a streamed voice reads.

**Out (non-goals):**
- Decoding, loading, sample-rate conversion of sources, and owning sound memory.
- Opening an output device, or any thread.
- Effects (filters, reverb), nested buses; Doppler, occlusion and HRTF.

## Constraints and key decisions

- The mixer runs at 48 000 Hz, stereo, 32-bit float, interleaved (L, R). Every source it reads
  is already at 48 kHz, with 1 or 2 channels.
- `render` is real-time: it never allocates, locks, waits or does I/O, because it runs on the
  audio thread. Everything it uses is allocated when the mixer is constructed.
- One game thread calls `send`, `receive` and `underrunCount`; one audio thread calls `render`.
  Each queue has exactly one writer and one reader.
- A voice is named by a `Handle<Voice>` chosen by the caller of `send`; the mixer stores it and
  finds a voice by linear search over its slots, because the slot count is small (tens). The null
  handle names no voice.
- Volumes are linear gains. A voice's effective gain is its volume × its bus's volume × the
  master volume.
- "Quietest" compares voice volume × bus volume as set, that is the targets of their ramps, so a
  voice still ramping in isn't taken for quiet. A stopping voice counts as silent, so it is
  stolen first.
- Every gain change (voice, bus, master) ramps linearly to its target over `kRampFrames` frames:
  the ramp's first frame already moves toward the target, and its frame `kRampFrames` − 1 is at
  it. A voice that is stopped ramps to silence over `kRampFrames`, then ends. A voice that is
  stolen ends at once, because its slot is needed in the same block.
- A stopping voice keeps its slot and still counts toward its sound's `maxConcurrent`. A `Stop` or
  `SetVolume` naming it is ignored; `SetPitch`, `SetPan` and `SetPosition` still apply. It ends `Stopped` when
  its ramp completes, even if its stream is underrunning meanwhile, and the ramp advances through
  underruns.
- Pan is clamped to [−1, 1]. A mono source is panned with constant power (gain L = cos θ,
  R = sin θ, θ = (pan + 1)·π/4). A stereo source is balanced: pan < 0 scales R by (1 + pan),
  pan > 0 scales L by (1 − pan).
- Pitch is a playback-rate ratio, clamped to [`kPitchMin`, `kPitchMax`]. A voice's position is
  fractional; each output frame is linearly interpolated between the two source frames around it,
  and the position advances by the pitch. Past the last frame, a non-looping voice reads 0 and a
  looping voice reads from frame 0, so a loop interpolates from its last frame into its first.
- A resident sound of 0 frames ends `Finished` at once, even when looping.
- A streamed voice ignores `looping`: a stream loops in whatever writes it.
- Space is right-handed: a listener's right axis is `forward × up`. The listener starts at the
  origin, `forward` (0, 0, −1), `up` (0, 1, 0), so right is +X. The mixer normalises `forward` and
  the right axis it derives; the caller guarantees `forward` and `up` are finite, non-zero and not
  parallel.
- A spatial voice's distance gain, with d the distance from the listener to the voice: 1 when
  d ≤ `minDistance`, `minDistance` / d when `minDistance` < d < `maxDistance`, 0 when
  d ≥ `maxDistance`. The caller guarantees 0 < `minDistance` < `maxDistance`, all finite.
- A spatial voice's pan is the dot product of the unit direction from the listener to the voice with
  the listener's unit right axis; at d = 0 it is 0. When d is not finite in float (an offset too
  large to square, or to subtract), the distance gain is 0 and the pan is the voice's last computed
  pan, 0 in its first block, so finite positions and listeners of any magnitude give finite output.
  The spatial pan replaces the voice's own pan: `SetPan` on a
  spatial voice is ignored, and so is `Play`'s `pan`. It is applied as any pan is (constant power for
  mono, balance for stereo).
- A spatial voice's effective gain is its volume × its distance gain × its bus's volume × the master
  volume. Distance gain and spatial pan are computed once per block, after the block's commands, and
  each moves linearly across the block from the previous block's value to the new one; a voice's
  first block starts at its computed values. Volume ramps (`kRampFrames`) apply on top, unchanged.
  Both are recomputed every block for every spatial voice, so a listener change reaches every voice.
- "Quietest" compares voice volume × bus volume × distance gain, the distance gain being the voice's
  last computed value (its computed value at start for a voice starting this block).
- A non-spatial voice ignores the listener and `SetPosition`.
- Voices are summed with no limiter; the output may exceed ±1, and the output stage clips it.
- The caller guarantees: bus indices below `busCount`, 1 or 2 channels, finite volumes, pitches
  and pans. The mixer checks none of these on the audio thread.
- No event is ever lost: the event queue holds 2 × `maxVoices` + `queueCapacity` events, which is
  more than can be pending, because each voice handle the caller holds ends once and each
  `ReleaseBank` command releases once. The mixer therefore never checks that an event was queued.

## Modules and interfaces

### Mixer  (audio/source/mixer/mixer.h, audio/source/mixer/mixer.cpp)

Mixes voices into buses and the master, spatialising those that have a position against the
listener it holds, applying commands at the start of each block and
reporting what ended. It owns the voice slots, the bus gains and both queues. Its internals are
split into `spsc_queue.h` (the fixed-size single-writer, single-reader queue both queues use),
`gain_ramp.h` (`kRampFrames` and the linear gain ramp) and `voice.h` (the voice slot, `ResidentSound`
and `SoundSource`), all in `audio/source/mixer/`. `vec3_math.h`, the vector helpers, is also in `audio/source/mixer/`. `Voice`, the handle tag, `LimitPolicy`,
`Vec3` and `Listener` are in `audio/include/ngen/audio/types.h`, namespace `ngen::audio`, since the public
API uses them.

**Interface:**
- `Vec3 { float x = 0; float y = 0; float z = 0; }` and
  `Listener { Vec3 position; Vec3 forward{0, 0, -1}; Vec3 up{0, 1, 0}; }`, plain aggregates with a
  defaulted `operator==`.
- `Mixer(const MixerDesc&)`: `MixerDesc { uint32_t busCount; uint32_t maxVoices; uint32_t queueCapacity; }`,
  every field defaulting to 0. The command queue holds `queueCapacity` commands, the event queue
  2 × `maxVoices` + `queueCapacity` events. Allocates every slot and both queues. All buses and the
  master start at volume 1.
- `[[nodiscard]] bool send(const MixerCommand&)` (game thread): queues a command; false when the
  queue is full, and the command is not queued.
- `[[nodiscard]] bool receive(MixerEvent&)` (game thread): takes the oldest event; false when there
  is none.
- `[[nodiscard]] uint64_t underrunCount() const` (game thread): how many runs of underrun blocks
  streamed voices have had since construction; a cumulative atomic count.
- `void render(std::span<float> output)` (audio thread): `output.size()` is 2 × frame count. Applies
  every queued command in order, then writes the mixed block, overwriting `output`.

**Commands** (`MixerCommand`, a `std::variant` of plain structs):
- `Play { Handle<Voice> voice; SoundSource source; uint32_t bus; uint64_t soundId; uint64_t bankId; float volume; float pitch; float pan; bool looping; int32_t priority; uint32_t maxConcurrent; LimitPolicy onLimit; }`.
  `SoundSource` is either `ResidentSound { const float* frames; uint32_t channels; uint64_t frameCount; }`
  or `StreamBuffer*`. `maxConcurrent` 0 means no limit. `LimitPolicy` is `Ignore`, `StopOldest` or
  `StopQuietest`. Defaults: bus 0, volume 1, pitch 1, pan 0, not looping, priority 0,
  `maxConcurrent` 0, `Ignore`. It also has `bool spatial; Vec3 position; float minDistance; float maxDistance;`
  with defaults not spatial, position (0, 0, 0), `minDistance` 1, `maxDistance` 50; position and
  distances are ignored when not spatial.
- `Stop { Handle<Voice> voice; }`, `SetVolume { voice; float volume; }`, `SetPitch { voice; float pitch; }`,
  `SetPan { voice; float pan; }`,
  `SetPosition { voice; Vec3 position; }`, `SetListener { Listener listener; }`.
- `SetBusVolume { uint32_t bus; float volume; }`, `SetMasterVolume { float volume; }`.
- `ReleaseBank { uint64_t bankId; }`: ends every voice of that bank at once, then emits `BankReleased`.

**Events** (`MixerEvent`, a `std::variant`):
- `VoiceEnded { Handle<Voice> voice; EndReason reason; }`, `EndReason` = `Finished`, `Stopped`,
  `Stolen`, `Dropped` (never started), `Released` (by `ReleaseBank`).
- `BankReleased { uint64_t bankId; }`: after it, the mixer holds no pointer into that bank.

**Requirements:**
- `Play` names a non-null voice handle no current voice holds (the caller guarantees it). A
  `Stop`, `SetVolume`, `SetPitch`, `SetPan` or `SetPosition` naming a voice the mixer doesn't hold, the null
  handle included, is ignored.
- `Play`, in order:
  1. If `maxConcurrent` > 0 and that many voices of `soundId` are playing: `Ignore` drops the new
     play; `StopOldest` ends the oldest of them (`Stolen`); `StopQuietest` ends the quietest of
     them, oldest on a tie (`Stolen`).
  2. If no slot is free: the quietest voice whose priority ≤ the new one's ends (`Stolen`),
     oldest on a tie; if there is none, the new play is dropped.
  3. A dropped play emits `VoiceEnded { Dropped }` and starts nothing.
  4. Otherwise the voice starts this block, its gain ramping from 0 to its volume.
- A resident voice that reaches its last frame ends with `Finished`, unless looping, when it
  continues from frame 0 with no gap.
- A streamed voice reads the frames its `StreamBuffer` has. When it has too few, the rest of the
  block is silence and the voice keeps its place; when the buffer is marked ended and drained,
  the voice ends with `Finished`.
- Every voice that ends emits exactly one `VoiceEnded`.
- A streamed voice's underrun counts once in `underrunCount` per run of blocks it underruns in. An
  underrun in the block where the voice ends isn't counted.

**Acceptance:**
- One mono voice of constant 0.5, volume 1, pan 0, bus and master 1: after the ramp, each output
  sample is 0.5 · cos(π/4) ≈ 0.35355.
- A resident sound of 100 frames, not looping, rendered in blocks of 64: the voice ends with
  `Finished` in the second block, and that block's frames 36–63 are 0.
- `maxConcurrent` 1, `Ignore`: a second `Play` of the same `soundId` emits `Dropped` for it, and the
  first keeps playing.
- `maxConcurrent` 2, `StopOldest`: a third play stops the first (`Stolen`); the second and third play.
- `maxVoices` 2, both playing at priority 0: a priority 1 play steals the quieter; a priority −1
  play is `Dropped`.
- `SetVolume` from 1 to 0 on a constant 1.0 mono source: the voice's level falls linearly to 0 over
  `kRampFrames` frames, then stays 0.
- Two mono voices of constant 0.8 at pan 0 sum to 2 · 0.8 · cos(π/4) ≈ 1.1314 per sample, unclipped.
- A non-looping mono sound [0, 1] at pitch 0.5: output frames are 0, 0.5, 1, 0.5, then the voice ends.
- The same sound looping at pitch 0.5: output frames are 0, 0.5, 1, 0.5, 0, 0.5, ….
- Pitch 2 on a 100-frame resident sound: the voice ends after 50 output frames.
- An empty `StreamBuffer` gives a silent block and adds 1 to `underrunCount`; refilled, the
  voice plays, and a later underrun adds 1 more.
- Each of the following uses a constant 1.0 mono source, volume, bus and master 1, measured after
  the volume ramp and once a block has passed with the position unchanged:
  - Spatial at (0, 0, −0.5), `minDistance` 1: each sample is cos(π/4) ≈ 0.70711 on both channels.
  - Spatial at (0, 0, −4), `minDistance` 1, `maxDistance` 50: each sample is 0.25 · cos(π/4) ≈ 0.17678.
  - Spatial at (0, 0, −50), `maxDistance` 50: output is silent.
  - Spatial at (3, 0, 0), `minDistance` 1, default listener: pan is 1, so L is 0 and R is 1/3 ≈ 0.33333.
  - The same voice with the listener's forward set to (1, 0, 0), up (0, 1, 0): right is (0, 0, 1),
    pan is 0, and L = R = (1/3) · cos(π/4) ≈ 0.23570.
  - A spatial voice at (0, 0, −1) moved by `SetPosition` to (0, 0, −2): over the next block of N
    frames each channel's sample falls linearly from cos(π/4) toward 0.5 · cos(π/4) (frame i at
    cos(π/4) · (1 − 0.5 · (i + 1) / N)), then stays at 0.5 · cos(π/4).
  - `maxVoices` 2, two spatial voices of volume 1 at distances 2 and 8 (`minDistance` 1): a third
    play at the same priority steals the one at distance 8.
  - Spatial at (1e20, 0, 0), default listener: every output sample is finite and 0.
  - Spatial at (3e38, 0, 0) with the listener at (−3e38, 0, 0): every output sample is finite
    and 0.
  - A spatial voice at (3, 0, 0), `minDistance` 1, moved by `SetPosition` to (1e20, 0, 0): over
    the next block of N frames, L stays 0 and R falls linearly from 1/3 toward 0 (frame i at
    (1/3) · (1 − (i + 1) / N)); every later sample is 0, and every sample is finite.

### StreamBuffer  (audio/source/mixer/stream_buffer.h, audio/source/mixer/stream_buffer.cpp)

A fixed-capacity lock-free ring of interleaved 48 kHz float frames, with one writer thread and one
reader thread, and an end-of-stream mark. It owns its storage.

**Interface:**
- `StreamBuffer(uint32_t channels, uint32_t capacityFrames)`.
- Writer: `uint32_t writableFrames() const`, `uint32_t write(std::span<const float>)` (whole
  frames; returns frames written), `void markEnded()`.
- Reader: `uint32_t read(std::span<float>)` (whole frames; returns frames read), `bool ended() const`
  (marked ended and empty). There is no reset: a buffer serves one stream.
- `uint32_t channels() const`, `uint32_t capacityFrames() const`.
- The caller guarantees `channels` is 1 or 2, `capacityFrames` above 0, and every span a whole
  number of frames. `markEnded` again does nothing; a `write` after `markEnded` writes nothing and
  returns 0.

**Requirements:**
- Read and write never block, allocate or lock; they synchronise with acquire/release atomics only.
- Frames are read in the order written, none lost or repeated, with any interleaving of the two threads.

**Acceptance:**
- Capacity 8: writing 10 frames writes 8; reading 5 then writing 5 writes 5; reading 8 returns the
  frames in order.
- A writer and a reader on two threads moving 1 000 000 frames see every frame once, in order.

## Tunables

Compile-time constants, `kRampFrames` in `gain_ramp.h` and `kPitchMin`, `kPitchMax` in `mixer.h`.

| Knob | Range | Default | Final |
|---|---|---|---|
| `kRampFrames` (gain ramp length) | 32–2048 frames | 256 (≈5 ms) | 256 |
| `kPitchMin` | 0.1–1 | 0.25 | 0.25 |
| `kPitchMax` | 1–8 | 4 | 4 |
