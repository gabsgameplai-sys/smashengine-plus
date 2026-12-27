import struct, sys, math
# usage: camline.py DRAWLOG NAME : the last CAM block as a cams.txt line (eye, target 10 units ahead, fov)
last = None
for l in open(sys.argv[1]):
    if l.startswith('CAM'):
        last = [struct.unpack('<f', struct.pack('<I', int(x, 16)))[0] for x in l.split(':', 1)[1].split()]
w = last
pos = w[44:47]
fwd = [-w[40], -w[41], -w[42]]
t = [pos[i] + fwd[i] * 10 for i in range(3)]
fov = 2 * math.degrees(math.atan(1.0 / w[53]))
print('%s %.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f' % (sys.argv[2], pos[0], pos[1], pos[2], t[0], t[1], t[2], fov))
