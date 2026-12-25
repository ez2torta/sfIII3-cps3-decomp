# mkin.py seed frames two_players > script : coin, start, then random play
import random,sys
seed,n,two=map(int,sys.argv[1:4]); R=random.Random(seed)
print('0 0 0 0 0')
f=900
def tap(f,sysb,l=6): print(f,0,0,'%x'%sysb,0); print(f+l,0,0,0,0)
for k in range(4): tap(f,0x100); f+=20
if two:
    for k in range(4): tap(f,0x200); f+=20
tap(f,0x3000 if two else 0x1000); f+=30
hold=0
while f<n:
    def lever(fwd):
        x=R.random()
        if x<.3: return fwd
        return R.choice((0,1,2,4,8,2|4,2|8,1|fwd))
    a=[0,0]; k=0; s=0
    for p in range(1+two):
        a[p]=lever(8 if p==0 else 4)
        if R.random()<.55: a[p]|=1<<R.randint(4,6)
        if R.random()<.45:
            b=R.randint(0,2)
            if p==0: k|=(8,4,2)[b]
            elif b<2: k|=(16,32)[b]
            else: s|=0x400
    if R.random()<.02: s|=0x1000|(0x2000 if two else 0)
    if R.random()<.006: s|=0x100
    print(f,'%x %x %x %x'%(a[0],a[1],s,k)); f+=R.randint(2,9)
