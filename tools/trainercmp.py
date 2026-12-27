#!/usr/bin/env python3
# trainercmp.py NAME [FROM TO STEP [TRACEDIR [SIMDIR]]]: the game's Trainer rows (the probe's "trainer" key, recorded with `smdev trace brawl NAME`) against ours (brawlsim --out,
# whose trace carries the same key): the status / motion / frame / x of both, the ticks where the status or motion differ marked <<<<. STEP 0 or large: only the changes.
# Claim brawl.pokemon.trainer-body. The random Wait / Move draws differ by design (divergence brawl.pokemon.trainer-ai).
import json,sys
n=sys.argv[1]
a=int(sys.argv[2]) if len(sys.argv)>2 else 0
b=int(sys.argv[3]) if len(sys.argv)>3 else 99999
st=int(sys.argv[4]) if len(sys.argv)>4 and int(sys.argv[4]) > 0 else 1000000
def load(p,key):
    d={}
    for l in open(p):
        j=json.loads(l)
        if 'trainer' in j: d[j['tick']]=j['trainer'][0]
    return d
tdir = sys.argv[5] if len(sys.argv) > 5 else '/tmp/smashengine/dev/traces/brawl'
sdir = sys.argv[6] if len(sys.argv) > 6 else '/tmp/smashengine/dev/sim'
g=load(tdir + '/' + n + '.exp.jsonl','trainer')
o=load(sdir + '/' + n + '.jsonl','trainer')
prev=None
for t in sorted(g):
    if not(a<=t<=b): continue
    gg=g[t]; oo=o.get(t)
    gs=(gg['status'],gg['motion']); os_=(oo['status'],oo['motion']) if oo else None
    if t%st==0 or gs!=prev or (os_!=gs):
        print(t,'game',gs,round(gg['frame']),round(gg['pos'][0],2),'| ours',os_,round(oo['frame']) if oo else None,round(oo['pos'][0],2) if oo else None,'' if gs==os_ else '  <<<<')
    prev=gs
