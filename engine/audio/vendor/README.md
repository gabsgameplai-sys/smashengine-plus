# Vendored audio decoders

Single-file decoders for UI themes' audio (`au_clip.c`), compiled once in `au_vendor.c` (warnings off:
third-party code). Each file carries its licence at its end; all three are a choice of public domain or
MIT No Attribution.

| file | version | source |
|---|---|---|
| `dr_wav.h` | v0.14.6 (dev) | github.com/mackron/dr_libs @ dfe8377631000664666519fdb83da193fd8037f4 |
| `dr_mp3.h` | v0.7.4 (dev) | github.com/mackron/dr_libs @ dfe8377631000664666519fdb83da193fd8037f4 |
| `stb_vorbis.c` | v1.22 | github.com/nothings/stb @ 1ee679ca2ef753a528db5ba6801e1067b40481b8 |

Unmodified. To update, replace the files and rerun `audio_clip` (engine/audio/tests/clip.c). Ogg Opus goes through libopus (not vendored).
