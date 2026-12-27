#!/usr/bin/env python3
"""Reads an Eden draw log from a FIFO and writes it gzip-compressed with repeated constant-buffer lines replaced by references.
usage: fd_fifo_filter.py FIFO OUT.gz
A CB line whose (stage, index, words) was seen before becomes `CBR f= s= i= size= #<id>`; a new one `CB ... #<id>` is kept whole."""
import sys, gzip, hashlib
fifo, out = sys.argv[1], sys.argv[2]
seen = {}
with open(fifo, 'r', errors='replace') as f, gzip.open(out, 'wt', compresslevel=4) as o:
    for l in f:
        if l.startswith('CB '):
            h, w = l.split(':', 1)
            t = h.split()
            key = hashlib.md5((t[2] + t[3] + w).encode()).digest()
            i = seen.get(key)
            if i is None:
                i = seen[key] = len(seen)
                o.write('%s #%d:%s' % (h, i, w))
            else:
                o.write('CBR %s #%d\n' % (' '.join(t[1:]), i))
        else:
            o.write(l)
