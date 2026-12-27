"""The game's match camera out of an Eden draw log (claim ult.stage.camera).
usage: camtable.py LOG.txt [name]  -> one cams.txt line (eye, a target 10 units ahead, the vertical fov) from the log's last CAM line.
Make the log with `EDEN_DRAWLOG=LOG.txt EDEN_DRAWLOG_CAM=1 probes/switch/run_probe.py --bg ...` (the probes build of Eden, probes/switch/NOTES.md):
a CAM line is the first 80 words of the vertex stage's constant buffer 3 of a draw with a 16:9 perspective projection, every 10th frame;
words 32-47 are the camera's world matrix (its +z in 40-42, the position in 44-46), word 48 cot(fov/2)/aspect, word 53 cot(fov/2)."""
import math, struct, sys

last = None
for l in open(sys.argv[1]):
    if l.startswith('CAM'):
        last = [struct.unpack('<f', struct.pack('<I', int(x, 16)))[0] for x in l.split(':', 1)[1].split()]
if not last:
    sys.exit('no CAM line')
w = last
pos = w[44:47]
fwd = [-w[40], -w[41], -w[42]]
t = [pos[i] + fwd[i] * 10 for i in range(3)]
fov = 2 * math.degrees(math.atan(1.0 / w[53]))
print('%s %.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%g' % (sys.argv[2] if len(sys.argv) > 2 else 'scene', pos[0], pos[1], pos[2], t[0], t[1], t[2], round(fov, 3)))
