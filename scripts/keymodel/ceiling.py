# Error anatomy on the test sets: of the loops the model doesn't get exactly right, how many are ambiguous from their notes
# or contradict their label. usage: ceiling.py model.json [list names...]
import sys,collections,numpy as np
from seqref import load_model, forward
from data import load
from metrics import pair_from_S
MAJ=np.array([0,2,4,5,7,9,11])
def scale(p): s=np.zeros(12,bool); s[(MAJ+p)%12]=True; return s
NAMES={'A':'relative major/minor: same notes, the other home note',
       'B':'a fifth away, and the one note that tells the two keys apart is not in the loop',
       'C':'the notes fit the answer better than the label (label wrong, modal, or pitched)',
       'D':'the notes fit both equally (chromatic or very few notes)',
       'E':'the notes fit the label better: a plain model error'}
def anatomy(nets,mb,name):
    X,R,C,*_=load(name)
    S=np.array([(lambda s: np.stack([s[:12],s[12:]],1))(forward(nets,x)) for x in X])
    sal=np.array([(x[:,:12]*x[:,24:25]).sum(0) for x in X]); sal/=np.maximum(sal.max(1,keepdims=True),1e-9)   # = the C++ salience chroma
    pr,pm,*_=pair_from_S(S,mb); r,m=R[:,0],R[:,1]
    mr=lambda a,b: np.where(b==1,(a+3)%12,a); tp=mr(r,m); pp=mr(pr,pm); ex=(pr==r)&(pm==m)
    cats=collections.Counter(); per=collections.defaultdict(collections.Counter)
    for i in np.where(~ex)[0]:
        strong=sal[i]>=0.3
        if tp[i]==pp[i]: c='A'
        else:
            lo=(strong&~scale(tp[i])).sum(); po=(strong&~scale(pp[i])).sum(); fifth=((pp[i]-tp[i])*7)%12 in (1,11)
            c='B' if fifth and lo==0 and po==0 else 'C' if lo>po else 'D' if lo==po else 'E'
        cats[c]+=1; per[C[i]][c]+=1
    return cats,(~ex).sum(),len(R),per
if __name__=='__main__':
    M,nets=load_model(sys.argv[1])
    for name in sys.argv[2:] or ['bench','holdout2']:
        cats,n,N,per=anatomy(nets,M['majorBias'],name)
        print(f'{name}: {n} of {N} not exactly right')
        for k in 'ABCDE': print(f'   {k} {NAMES[k]}: {cats[k]} ({100*cats[k]/max(n,1):.0f}%)')
        print('   by source:',{c:dict(v) for c,v in sorted(per.items())})
