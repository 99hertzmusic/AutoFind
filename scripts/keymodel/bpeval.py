from mlp import *
def loadbp(name):
    d={}
    import glob
    for f in glob.glob('bpf/%s-*.tsv'%name):
        for l in open(f):
            t=l.rstrip('\n').split('\t'); d[t[0]]=np.array([float(x) for x in t[4:]])
    return d
def merged(feat,name):
    R,F,C,G=load(feat); bp=loadbp(name)
    keep=[i for i,g in enumerate(G) if g in bp]
    B=np.array([bp[G[i]] for i in keep])
    return R[keep],F[keep],[C[i] for i in keep],[G[i] for i in keep],B
sets={k:merged('feat-%s.tsv'%k,k) for k in ('train2','bench','holdout2')}
bb={'bpfull':(0,12),'bpbass':(12,24),'bplow':(24,36),'bpnotes':(36,48),'bpfirst':(48,60),'bplast':(60,72),'bplong':(72,84)}
def phi2(F,B,blocks,k):
    parts=[]
    for b in blocks:
        if b in bb: a,e=bb[b]; v=B[:,a:e]
        else: a,e=blocks_[b]; v=F[:,a:e]
        parts.append(norm(rotate(v,k)))
    return np.concatenate(parts,1)
from train import blocks as blocks_
def P2(F,B,bl): return np.stack([phi2(F,B,bl,k) for k in range(12)],1)
def top2(S,R):
    maj=S[:,:,0]; mn=np.roll(S[:,:,1],-9,axis=1); ps=np.logaddexp(maj,mn)
    order=np.argsort(-ps,1)[:,:2]; truepair=np.where(R[:,1]==0,R[:,0],(R[:,0]+3)%12)
    return ((order[:,0]==truepair)|(order[:,1]==truepair)).mean()*100
def pair_pred(S,mb=0.5):
    maj=S[:,:,0]; mn=np.roll(S[:,:,1],-9,axis=1); k=np.logaddexp(maj,mn).argmax(1); n=np.arange(len(k))
    ismaj=maj[n,k]+mb>mn[n,k]; return np.where(ismaj,k,(k+9)%12), np.where(ismaj,0,1)
for bl in [['full','roots'],['bpfull','bpbass'],['bpfull','bplow'],['bpnotes','bplow','bplast'],['full','roots','bpfull','bplow'],['full','roots','bpnotes','bplow','bplast','bplong']]:
    Rt,Ft,Ct,Gt,Bt=sets['train2']; Pt=P2(Ft,Bt,bl)
    ms=[train_mlp(Rt,Pt,H=8,l2=1e-3,bal=0.5,seed=s) for s in range(3)]
    line='%-40s'%'+'.join(bl)
    for nm in ('bench','holdout2'):
        R,F,C,G,B=sets[nm]; P=P2(F,B,bl)
        S=sum(np.maximum(P@p['W1']+p['b1'],0)@p['W2']+p['b2'] for p in ms)/len(ms)
        o=score(R,*pair_pred(S),C)
        voc=o['cats'].get('vocal',(0,0))[0]
        line+=' | %s ex %.1f rel %.1f 5th %.1f top2 %.1f voc %.1f'%(nm[:5],o['exact'],o['rel'],o['fifth'],top2(S,R),voc)
    print(line,flush=True)
