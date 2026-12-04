# Pack-wise 5-fold cross-validation on the TRAINING loops (decisions are made here, never on the two test sets).
# usage: cv_seq.py H,k1,k2,seed,epochs
import sys,random,numpy as np
from seqmodel import fit, predict
from data import load
from metrics import pair_from_S, report
H,k1,k2,seed,ep=[int(x) for x in sys.argv[1].split(',')]
X,R,C,G,*_=load(sys.argv[2] if len(sys.argv)>2 else 'train4')
isA=R[:,1]==2   # root-only labels: trained on, not scored
ug=sorted(set(G)); random.Random(1).shuffle(ug); f={g:i%5 for i,g in enumerate(ug)}; fo=np.array([f[g] for g in G])
S=np.zeros((len(R),12,2),np.float32)
for k in range(5):
    tr=np.where(fo!=k)[0]; te=np.where(fo==k)[0]
    S[te]=predict(fit(X,R,tr,H=H,k1=k1,k2=k2,seed=seed,epochs=ep),X,te)
import pickle; pickle.dump(S,open('cvS-train4.pkl','wb'))
for mb in (0.0,0.25,0.5,0.75,1.0):
    out=pair_from_S(S,mb); m=~isA
    print('major lean',mb,'| labelled loops:',report(R[m],[C[i] for i in np.where(m)[0]],tuple(o[m] for o in out))[0].split('\n')[0],
          '| called major %.1f%% (really %.1f%%)'%(100*(out[1][m]==0).mean(),100*(R[m,1]==0).mean()))
