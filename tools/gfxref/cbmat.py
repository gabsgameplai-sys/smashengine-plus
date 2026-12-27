"""Vertex constant buffer 4 (a draw's model matrix: three basis columns, then the translation) of the last logged frame, for the draws using FS_HASH with N_INDEX indices (research/ultimate/graphics.md round 16).
usage: cbmat.py LOG FS_HASH N_INDEX   (LOG captured with EDEN_DRAWLOG_FS=FS_HASH)"""
import sys,struct
log,fs,n=sys.argv[1:4]
cur=False;last=None
out={}
for l in open(log):
    if l.startswith('CBFS'):
        p=l.split(); cur=p[1]==fs and p[2]=='n='+n; continue
    if cur and l.startswith('CB '):
        h,w=l.split(':',1); t=h.split()
        if t[2]!='s=0': continue
        out[(int(t[1][2:]),int(t[3][2:]))]=[struct.unpack('<f',struct.pack('<I',int(x,16)))[0] for x in w.split()]
fr=max(f for f,i in out)
for (f,i),v in sorted(out.items()):
    if f!=fr or i not in (4,): continue
    print('buf',i,len(v))
    for k in range(0,min(len(v),64),4): print(k,[round(x,3) for x in v[k:k+4]])
