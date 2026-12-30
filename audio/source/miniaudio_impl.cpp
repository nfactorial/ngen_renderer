// Spec: audio-device. Behaviour changes go through it.
// miniaudio's and stb_vorbis's one implementation, with device I/O enabled. Every other file
// includes their headers only.

// stb_vorbis is how miniaudio decodes Ogg Vorbis: its header goes in before miniaudio's, its
// implementation after, so miniaudio's Vorbis backend is compiled in.
#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
