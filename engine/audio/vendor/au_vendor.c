// au_vendor.c — the vendored decoders' implementations, compiled once for au_clip.c (built without our
// warnings: third-party code). Presentation only.
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#include "dr_wav.h"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.c"
