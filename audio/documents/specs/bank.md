# Sound bank — Spec

> - **Template:** v1 · **ID:** sound-bank
> - **Status:** built
> - **Blocked by:** [Mixer](mixer.md), [Worker](worker.md)
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: [audio](../technical/audio.md) · Inputs: none

## Goal

A bank is a group of sounds loaded and freed together. The bank store loads a bank in the
background from the caller's list of entries, decoding resident sounds into memory and setting up
a stream for each streamed sound, all at the mixer's 48 kHz, and keeps the total within a memory
budget. It owns every sound's memory and frees a bank only once the mixer has let go of it.

## Scope

**In:** bank entries and their settings; background decoding of WAV, Ogg Vorbis and MP3 from
memory or a read callback; conversion to 48 kHz float with 1 or 2 channels; the memory budget;
streams for streamed sounds; unloading.
**Out (non-goals):** file paths and file I/O; sharing one source between banks (each load is
new); an archive or bank file format; other formats.

## Constraints and key decisions

- Every sound belongs to a bank; a single sound is a bank of one.
- Decoding uses miniaudio's `ma_decoder` (WAV, MP3, and Ogg Vorbis through stb_vorbis), configured
  to output f32 at 48 000 Hz, keeping 1 or 2 channels and downmixing more than 2 to stereo.
  miniaudio is pinned to 0.11.26 and fetched with `FetchContent`; stb_vorbis (v1.22) comes from
  miniaudio's `extras/`. Both are implemented in one translation unit, `audio/source/miniaudio_impl.cpp`.
- A resident sound is decoded whole on the worker. A streamed sound keeps its decoder, which the
  worker uses to refill its `StreamBuffer`.
- A streamed sound plays at most one voice at a time: its `maxConcurrent` is 1 and its `onLimit` is
  `StopOldest` whatever the entry says, because it has one stream: playing it again while its
  voice lives cuts that voice at once. Its `looping` is still the entry's value in `SoundInfo`.
- A source is either memory (`std::span<const std::byte>`) or a `ReadCallback` (read and seek
  functions). A resident sound's memory source must stay valid until its bank is ready or
  failed; a streamed sound's source must stay valid until its bank is unloaded.
- A `ReadCallback` source is read as miniaudio asks: a read of 0 bytes is the end of the data;
  `seek` is only ever asked for absolute offsets, so a relative seek is computed from the position
  the decoder tracks, and a seek from the end is refused. The decoder seeks to 0 before each
  `ma_decoder_init`, the second init of a downmix included.
- The budget counts resident PCM bytes plus each stream's buffer bytes (`streamBufferFrames` ×
  channels × 4), for every bank loaded or loading; a decoder's own state isn't counted. A bank that
  would exceed it fails with `ErrorCode::OutOfMemory`, and frees what it took.
- A resident sound whose length the format reports is counted whole before decoding; one that
  doesn't (Ogg Vorbis) is counted a chunk at a time as it is decoded, so a sound too big for the
  budget fails without being decoded whole. A resident sound's memory is trimmed to its size, so it
  holds what the budget counts. A sound of 0 frames is accepted.
- A looping streamed sound loops in its decoder: at the end it seeks to frame 0 and keeps writing,
  so the stream never ends. A decode read error ends a stream, and so does a looping stream whose
  seek to frame 0 fails or that reads 0 frames right after it. The stream records why, once, for
  the game thread: the decoder's error (the miniaudio call and its result) for a read error; that
  rewinding to the start failed, with the decoder's error; or that the looping stream read nothing
  after rewinding. The buffer is still marked ended, so the voice ends once its buffered frames are
  read, and the stream writes nothing more. The worker thread writes the record and publishes it
  with a release store; the game thread reads it after an acquire load, so the record is never read
  half-written, and the audio thread neither writes nor reads it.
- A bank's streams are registered with the worker once the bank is `Ready`, and removed from it
  before their memory is freed.
- Unloading never frees memory the mixer may read: it sends `ReleaseBank`, and frees on
  `BankReleased`. When the mixer's command queue is full, the bank stays pending release and
  `retryReleases()` sends it again, until the mixer accepts it.
- The caller guarantees `streamBufferFrames` is within the range under Tunables; the store doesn't
  check it.

## Modules and interfaces

### BankStore  (audio/source/bank/bank_store.h, audio/source/bank/bank_store.cpp)

Owns all banks and their sounds, their decoded memory and streams, and the budget. Runs on the
game thread, using the worker for decoding and the mixer for releasing. The budget is
`MemoryBudget` in `audio/source/bank/memory_budget.h`, an atomic count the worker reserves against while
it decodes and the game thread releases.

**Interface:**
- `BankStore(Worker&, Mixer&, size_t memoryBudget, uint32_t streamBufferFrames)`. Not copyable.
- `~BankStore()`: discards its jobs on the worker (it is their `JobOwner`), then removes the streams
  from the worker and frees every bank, a bank still loading included, returning every bank's
  reservation to the budget. The mixer must not read any of it by then, so the audio thread is
  stopped first.
- `[[nodiscard]] std::expected<BankLoad, Error> load(std::span<const BankEntry>)`: validates the
  entries and submits the load; the `BankLoad` has one sound per entry, in entry order.
- `[[nodiscard]] std::expected<BankState, Error> state(Handle<Bank>) const`: `Loading` or `Ready`;
  the load's error once it failed; `InvalidArgument` for a null or stale handle.
- `void unload(Handle<Bank>)`: the bank and its sounds' handles are stale at once; a null or stale
  handle is ignored.
- `[[nodiscard]] const SoundInfo* sound(Handle<Sound>) const`: for a sound in a `Ready` bank, its
  `SoundSource` for the mixer, bus, settings, `soundId` and `bankId`; nullptr otherwise.
  `SoundInfo { SoundSource source; BusId bus; float volume; uint32_t maxConcurrent; LimitPolicy onLimit; int32_t priority; bool looping; uint64_t soundId; uint64_t bankId; }`.
  `SoundInfo` is defined in `bank_store.h`, not in the public header.
- `void onBankReleased(uint64_t bankId)`: frees that bank's memory.
- `void retryReleases()`: sends `ReleaseBank` for each bank pending release whose send was
  rejected; called once a frame.
- `takeStreamFailures(callback)`: calls `callback` once for each stream of a `Ready` bank that has
  ended early since the last call, with the sound's handle (stale once its bank is unloaded), its
  entry index and the reason, on the game thread, after it has scanned every bank, so the callback
  may call back into the store. A stream is reported once, however often this is called; a stream
  whose first fill failed is reported once its bank is `Ready`.

**Public types** (`audio/include/ngen/audio/bank.h`, namespace `ngen::audio`):
- `BankEntry { SoundData source; SoundFormat format; bool streamed = false; BusId bus; float volume = 1; uint32_t maxConcurrent = 0; LimitPolicy onLimit = LimitPolicy::StopOldest; int32_t priority = 0; bool looping = false; }`
- `SoundData` = `std::variant<std::span<const std::byte>, ReadCallback>`;
  `ReadCallback { std::function<size_t(std::span<std::byte>)> read; std::function<bool(uint64_t offset)> seek; }`.
- `SoundFormat` = `Wav`, `OggVorbis`, `Mp3`. `BusId { uint32_t index; }`. `BankState` = `Loading`, `Ready`.
- `BankLoad { Handle<Bank> bank; std::vector<Handle<Sound>> sounds; }`, what `load` returns.
- Handle tags `Bank` and `Sound`.

**Requirements:**
- `load` returns `InvalidArgument`, naming the entry index, for: no entries; an empty memory span;
  a `ReadCallback` missing `read` or `seek`; volume below 0 or not finite (NaN or infinite).
- A bank whose decoding fails on any entry fails as a whole, with an error naming the entry and the
  miniaudio call and its result.
- A bank is `Ready` once every resident sound is decoded and every stream has its first buffer
  filled, and the game thread has run the load's completion in `Worker::runCompleted`.
- Bus indices are checked by the caller (the device), which knows the bus count.

**Acceptance:**
- A bank of one 44.1 kHz mono WAV of 44 100 frames becomes `Ready` with a resident sound of 48 000
  frames, 1 channel.
- A stereo 48 kHz WAV of 1 000 frames counts 8 000 bytes against the budget; with a budget of
  7 999 bytes its bank fails with `OutOfMemory`, and `state` returns that error.
- After that failure, a bank of a 4 000-byte sound fits a budget of 7 999 bytes.
- A bank with one valid and one corrupt entry fails, naming entry 1.
- `load` with an entry whose volume is +infinity returns `InvalidArgument` naming that entry's
  index, and creates no bank.
- `unload` of a `Ready` bank: `state` returns `InvalidArgument` at once; its memory is counted until
  `onBankReleased`, then not.
- `unload` while the mixer's command queue is full: the bank's memory stays counted; once there
  is room, `retryReleases` sends the release, and after `onBankReleased` it is freed.
- `unload` while `Loading`: when the load finishes, its memory is freed and nothing becomes `Ready`.
- A streamed Ogg entry from a `ReadCallback` becomes `Ready` with a stream whose buffer holds its
  first frames; a looping one keeps refilling past its end.
- Destroying the store while a load is on the worker returns once that load's work ends; its
  completion never runs; a completion of another owner still pending runs at the next
  `runCompleted`, not during the destructor.
- A streamed entry with `onLimit` `Ignore` gets a `SoundInfo` with `maxConcurrent` 1 and `onLimit`
  `StopOldest`.
- A looping streamed sound whose seek to frame 0 fails at its end is reported once by
  `takeStreamFailures`, as having failed to rewind, naming its entry index and the miniaudio call
  and result; a second call reports nothing.
- A looping streamed sound whose `ReadCallback` returns 0 frames after a seek to 0 is reported once,
  as having read nothing after rewinding.
- A non-looping streamed sound that reaches its end normally is never reported.

### PcmSource  (audio/source/bank/pcm_source.h)

Where a stream reads its decoded interleaved float frames from: an abstract class (deleted copies,
virtual destructor) with one implementation in the library, `SoundDecoder`, and test doubles that
fail on demand, since a miniaudio decoder rarely reports a read error.

**Interface:**
- `uint32_t channels() const`.
- `[[nodiscard]] std::expected<uint32_t, Error> read(std::span<float>)`: reads up to
  `size / channels()` whole frames and returns how many; 0 at the end.
- `[[nodiscard]] std::expected<void, Error> seekToStart()`: back to frame 0.

### SoundDecoder  (audio/source/bank/sound_decoder.h, audio/source/bank/sound_decoder.cpp)

A `final` `PcmSource` that decodes one encoded sound to interleaved 48 kHz float with 1 or 2
channels, wrapping `ma_decoder` so that no miniaudio header leaves `audio/source/`. It owns the
`ma_decoder` and its read callback.

**Interface:**
- `[[nodiscard]] static std::expected<std::unique_ptr<SoundDecoder>, Error> create(const SoundData&, SoundFormat)`:
  fails, naming the miniaudio call and its result, when the data isn't the given format or the
  decoder can't be set up. A memory source must stay valid for the decoder's life.
- `channels()`, `read` and `seekToStart` as `PcmSource` gives them; `uint64_t lengthFrames() const`:
  the length in frames, or 0 when the format can't tell without decoding it (Ogg Vorbis).

### SoundStream  (audio/source/bank/sound_stream.h, audio/source/bank/sound_stream.cpp)

A streamed sound: its `PcmSource` and the `StreamBuffer` the mixer reads, which `refill()` keeps
full. It is a `final` `Refillable`, and owns both.

**Interface:**
- `SoundStream(std::unique_ptr<PcmSource>, uint32_t bufferFrames, bool looping)`;
  `StreamBuffer& buffer()`; `void refill()` reads from the source until the buffer is full or the
  stream ends, allocating nothing. At the end of a non-looping sound it marks the buffer ended. A
  stream that has ended early does nothing on later refills.
- `std::optional<std::string> takeFailure()` (game thread): why the stream ended early, the first
  time it is asked after that; nothing before and nothing after.

**Acceptance:**
- A stream whose `PcmSource` fails a read partway marks its buffer ended after the frames already
  read, and `takeFailure()` gives the failing call and its result once, then nothing.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| `streamBufferFrames` (per stream) | 4 800–96 000 | 24 000 (0.5 s) | |
