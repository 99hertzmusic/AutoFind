from mlp import *
import random
Rt,Ft,Ct,Gt=load('feat-train2.tsv'); Rb,Fb,Cb,_=load('feat-bench.tsv'); Rh,Fh,Ch,_=load('feat-holdout2.tsv')
kind={'blocks':['full','roots']}
M=json.load(open('model.json')); models=[{k:np.array(v) for k,v in p.items()} for p in M.values()]
def scores(P):
    S=sum(np.maximum(P@p['W1']+p['b1'],0)@p['W2']+p['b2'] for p in models)/len(models); return S  # N,12,2 (k, mode)
def pair_pred(S,mb):
    maj=S[:,:,0]; mn=np.roll(S[:,:,1],-9,axis=1)   # minor whose relative major is k: minor root = k+9
    pairscore=np.logaddexp(maj,mn); k=pairscore.argmax(1); n=np.arange(len(k))
    ismaj=maj[n,k]+mb>mn[n,k]
    return np.where(ismaj,k,(k+9)%12), np.where(ismaj,0,1)
# choose mb on the validation split (model retrained without val)
grp=['/'.join(g.split('/')[:7]) for g in Gt]; ug=sorted(set(grp)); random.Random(1).shuffle(ug); val=set(ug[:len(ug)//5]); iv=np.array([g in val for g in grp])
Pt=Phi(Ft,kind); vm=[train_mlp(Rt[~iv],Pt[~iv],H=8,l2=1e-3,bal=0.5,seed=s) for s in range(3)]
Sv=sum(np.maximum(Pt[iv]@p['W1']+p['b1'],0)@p['W2']+p['b2'] for p in vm)/3
for mb in (0,0.25,0.5,0.75,1.0,1.5):
    o=score(Rt[iv],*pair_pred(Sv,mb),[]); print('VAL mb',mb,fmt(o),'balanced %.1f'%((o['maj_exact']+o['min_exact'])/2))
for mb in (0,0.5,1.0):
    for name,F,R,C in (('bench',Fb,Rb,Cb),('hold2',Fh,Rh,Ch)):
        print(name,'mb',mb,fmt(score(R,*pair_pred(scores(Phi(F,kind)),mb),C)))
