# float64 numpy reference of the C++ sequence model + reader for AutoFindBench "frames" dumps.
import numpy as np, json
def load_model(path):
    M=json.load(open(path)); return M,[{k:np.array(v,np.float64) for k,v in n.items()} for n in M['nets']]
def forward(nets,X):
    X=X.astype(np.float64); T=len(X); v=X[:,26]; S=np.zeros(24)
    for k in range(12):
        idx=(np.arange(12)+k)%12
        a=X[:,idx]; b=X[:,12+idx]
        a=(a/np.maximum(a.sum(1,keepdims=True),1e-6)-1/12)*v[:,None]; b=(b/np.maximum(b.sum(1,keepdims=True),1e-6)-1/12)*v[:,None]
        z=np.concatenate([a,b,X[:,24:27]],1)   # T,27
        for n in nets:
            def conv(x,W,bias):
                K=W.shape[2]; p=K//2; xp=np.pad(x,((p,p),(0,0))); y=np.tile(bias,(len(x),1))
                for j in range(K): y+=xp[j:j+len(x)]@W[:,:,j].T
                return np.maximum(y,0)
            h=conv(conv(z,n['c1.weight'],n['c1.bias']),n['c2.weight'],n['c2.bias'])
            w=v*np.maximum(X[:,24],0); mean=(h*w[:,None]).sum(0)/max(w.sum(),1e-6)
            mx=np.where(v[:,None]>0,h,-1e4).max(0)
            g=np.maximum(n['g1.weight']@np.concatenate([mean,mx])+n['g1.bias'],0); o=n['g2.weight']@g+n['g2.bias']
            S[k]+=o[0]/len(nets); S[k+12]+=o[1]/len(nets)
    return S
def pick(S,mb):
    maj=S[:12]; mn=np.roll(S[12:],-9); ps=np.logaddexp(maj,mn); k=int(ps.argmax())
    return (k,0) if maj[k]+mb>mn[k] else ((k+9)%12,1)
def cpp_scores(Sr,mb):
    """the C++ swaps the picked key's score with the top score so the shown key is on top"""
    S=Sr.copy(); r,m=pick(S,mb); p=r+12*m; b=int(S.argmax())
    if S[p]<S[b]: S[p],S[b]=S[b],S[p]
    return S
