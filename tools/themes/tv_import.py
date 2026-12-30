#!/usr/bin/env python3
"""tv_import.py: fills the TV channel's media (data/tv/media/, gitignored) from the player's own video files.

    python3 tools/themes/tv_import.py SRC [--out DIR] [--force]

data/tv/playlist.toml lists the clips; a clip's `file` is its YouTube id plus .mkv. SRC is a folder holding the player's copy of each
video, found by the id in its file name (any container). Every clip is recompressed to 360 p (the height; the aspect kept, 30 fps
at most), 10-bit HEVC (x265, CRF 29 (32 for two busy ones), medium) with stereo Opus at 64 kbps, which comes to about 350 kbps, the size of a 360 p
YouTube download. A clip already at 360 p or less in HEVC + Opus is copied as it is. A clip SRC lacks is listed and skipped.
Idempotent: a finished output is kept (--force redoes it). Python 3 standard library plus the ffmpeg and ffprobe binaries.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CRF = {"A60AjGrwEyo": 32, "KhsOW-_TwfU": 32}   # busy picture: a higher CRF keeps these near the others' bitrate (the rest: 29)
ALIAS = {"jX9hbbA-WP4": "smashdoc"}
SILENT = {"JB52Tgvd_7k"}   # encoded without a sound track: the TV keeps the shell's music playing over these   # a clip whose source file isn't named by its YouTube id


def clips(playlist):
    with open(playlist, encoding="utf-8") as f:
        return re.findall(r'^file\s*=\s*"([^"]+)"', f.read(), re.M)


def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-of", "json", path], capture_output=True, text=True).stdout
    return json.loads(out or "{}").get("streams", [])


def encode(src, dst, crf, silent=False):
    st = probe(src)
    v = next((s for s in st if s.get("codec_type") == "video"), {})
    a = next((s for s in st if s.get("codec_type") == "audio"), {})
    if silent:
        if v.get("codec_name") == "hevc" and int(v.get("height", 9999)) <= 360:
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", src, "-map", "0:v:0", "-c", "copy", "-an",
                            "-map_metadata", "-1", "-map_chapters", "-1", dst], check=True)
            return
        a = {}
    if v.get("codec_name") == "hevc" and a.get("codec_name") == "opus" and int(v.get("height", 9999)) <= 360 and src.endswith(".mkv"):
        shutil.copyfile(src, dst)
        return
    cmd = ["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", src, "-map", "0:v:0"] + ([] if silent else ["-map", "0:a:0"]) + [
           "-vf", "scale=-2:360:flags=lanczos,fps=30,format=yuv420p10le", "-r", "30",
           "-c:v", "libx265", "-preset", "medium", "-crf", str(crf), "-pix_fmt", "yuv420p10le", "-tag:v", "hvc1", "-x265-params", "log-level=error",
           ] + (["-an"] if silent else ["-c:a", "libopus", "-b:a", "64k", "-ac", "2", "-ar", "48000"]) + ["-map_metadata", "-1", "-map_chapters", "-1", dst]
    subprocess.run(cmd, check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src")
    ap.add_argument("--out", default=os.path.join(HERE, "..", "..", "data", "tv", "media"))
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    names = [n for n in os.listdir(a.src) if not n.endswith(".json")]
    missing = []
    for f in clips(os.path.join(a.out, "..", "playlist.toml")):
        dst = os.path.join(a.out, f)
        if os.path.exists(dst) and not a.force:
            continue
        vid = os.path.splitext(f)[0]
        hit = next((n for n in sorted(names) if vid in n or ALIAS.get(vid, "\0") in n), None)
        if not hit:
            missing.append(f)
            continue
        print("%s <- %s" % (f, hit))
        encode(os.path.join(a.src, hit), dst + ".part.mkv", CRF.get(vid, 29), vid in SILENT)
        os.replace(dst + ".part.mkv", dst)
    if missing:
        print("not in SRC (skipped): " + ", ".join(missing), file=sys.stderr)


if __name__ == "__main__":
    main()
