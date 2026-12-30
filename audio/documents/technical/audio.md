# ngen_audio — technical choices

Background for the specs in [documents/specs/](../specs/README.md). Not needed to build.

## How much of miniaudio to use

**Selected:** miniaudio's `ma_device` for output and `ma_decoder` (with stb_vorbis for Ogg) for
decoding. The mixer, buses, voice limits and stealing are ngen_audio's own.

- **miniaudio's engine (`ma_engine`, node graph)** was deemed unacceptable because the mixer would
  not be ngen's to test: its behaviour could only be checked through a real device, not the fake
  backend, and its real-time guarantees (no allocation or locks on the audio thread) would be
  miniaudio's, not stated and tested here. Voice stealing by priority and per-sound concurrency
  limits would be built around it anyway.
- **Our own decoders too (dr_wav, stb_vorbis, dr_mp3 directly)** was deemed unacceptable because
  it adds code and per-format paths for no gain: `ma_decoder` already wraps those same libraries
  behind one interface, with sample-rate and channel conversion.

## The mixer's sample rate

**Selected:** the mixer always runs at 48 kHz; sounds are converted to 48 kHz when loaded (streams
when refilled), and miniaudio converts the mix to the output device's rate.

- **Mixing at the output device's own rate** was deemed unacceptable because the output follows
  the system default device: when a switch changes the rate (USB headset at 44.1 kHz, say), every
  loaded bank would have to be converted again, or play at the wrong pitch until it was. A fixed
  rate costs one resampling step at output, done by miniaudio, and makes the mixer's output
  independent of the hardware.
