import numpy as np, sys, json, collections
def load(p):
    R=[];F=[];C=[];G=[]
    for l in open(p):
        t=l.rstrip('\n').split('\t')
        v=np.array([float(x) for x in t[4:100]],dtype=np.float64)
        if v[:12].sum()<=0: continue
        R.append((int(t[1]),int(t[2]))); F.append(v); C.append(t[3]); G.append(t[0])
    return np.array(R),np.array(F),C,G
blocks={'full':(0,12),'bass':(12,24),'start':(24,36),'end':(36,48),'lowest':(48,60),'roots':(84,96)}
def norm(v):
    s=v.sum(1,keepdims=True); s[s<=0]=1; v=v/s; return v-v.mean(1,keepdims=True)
def rotate(v,k): return np.roll(v,-k,axis=1)
def phi(F,kind,k):
    parts=[]
    for b in kind['blocks']:
        a,e=blocks[b]; parts.append(norm(rotate(F[:,a:e],k)))
    if kind.get('chords'):
        ch=F[:,60:84]; parts.append(norm(rotate(ch[:,:12],k))); parts.append(norm(rotate(ch[:,12:],k)))
    if kind.get('quad'):
        f=rotate(F[:,0:12],k); f=f/np.maximum(f.max(1,keepdims=True),1e-9)
        iu=np.triu_indices(12)
        parts.append((f[:,:,None]*f[:,None,:])[:,iu[0],iu[1]]*0.3)
    return np.concatenate(parts,1)
def Phi(F,kind): return np.stack([phi(F,kind,k) for k in range(12)],1)   # N,12,D
def train(R,P,l2=1e-3,epochs=3000,lr=0.05,bal=0.0):
    N,_,D=P.shape; W=np.zeros((2,D)); b=np.zeros(2)
    y=R[:,1]*12+R[:,0]
    nm=np.bincount(R[:,1],minlength=2); cw=(N/(2*np.maximum(nm,1)))**bal; sw=cw[R[:,1]]
    mW=np.zeros_like(W); vW=np.zeros_like(W); mb=np.zeros(2); vb=np.zeros(2)
    for t in range(1,epochs+1):
        S=np.einsum('nkd,md->nmk',P,W)+b[None,:,None]   # N,2,12
        S=S.reshape(N,24); S-=S.max(1,keepdims=True); E=np.exp(S); Pr=E/E.sum(1,keepdims=True)
        G=Pr.copy(); G[np.arange(N),y]-=1; G*=sw[:,None]/sw.sum()
        G=G.reshape(N,2,12)
        gW=np.einsum('nmk,nkd->md',G,P)+l2*W; gb=G.sum((0,2))
        mW=0.9*mW+0.1*gW; vW=0.999*vW+0.001*gW**2; mb=0.9*mb+0.1*gb; vb=0.999*vb+0.001*gb**2
        W-=lr*(mW/(1-0.9**t))/(np.sqrt(vW/(1-0.999**t))+1e-8); b-=lr*(mb/(1-0.9**t))/(np.sqrt(vb/(1-0.999**t))+1e-8)
    return W,b
def predict(P,W,b):
    S=np.einsum('nkd,md->nmk',P,W)+b[None,:,None]; S=S.reshape(len(P),24); i=S.argmax(1)
    return i%12, i//12
def score(R,pr,pm,C,label=''):
    r=R[:,0]; m=R[:,1]
    exact=(pr==r)&(pm==m)
    rel=exact|((pm!=m)&(pr==np.where(m==1,(r+3)%12,(r+9)%12)))
    fif=rel|((pm==m)&np.isin((pr-r)%12,[5,7]))
    out={'n':len(r),'exact':exact.mean()*100,'rel':rel.mean()*100,'fifth':fif.mean()*100,
         'maj_exact':exact[m==0].mean()*100 if (m==0).any() else 0,'min_exact':exact[m==1].mean()*100,'n_maj':int((m==0).sum()),
         'maj_rel':rel[m==0].mean()*100 if (m==0).any() else 0}
    cats=collections.defaultdict(list)
    for i,c in enumerate(C): cats[c].append(rel[i])
    out['cats']={c:(np.mean(v)*100,len(v)) for c,v in cats.items()}
    return out
def fmt(o): return 'exact %.1f rel %.1f fifth %.1f | maj %.1f (rel %.1f, n=%d) min %.1f'%(o['exact'],o['rel'],o['fifth'],o['maj_exact'],o['maj_rel'],o['n_maj'],o['min_exact'])
