from train import *
import random
def train_mlp(R,P,H=16,l2=1e-3,epochs=2500,lr=0.01,bal=0.0,seed=0):
    rng=np.random.default_rng(seed); N,_,D=P.shape
    p={'W1':rng.normal(0,1/np.sqrt(D),(D,H)),'b1':np.zeros(H),'W2':rng.normal(0,1/np.sqrt(H),(H,2)),'b2':np.zeros(2)}
    y=R[:,1]*12+R[:,0]; nm=np.bincount(R[:,1],minlength=2); sw=((N/(2*np.maximum(nm,1)))**bal)[R[:,1]]; sw=sw/sw.sum()
    m={k:np.zeros_like(v) for k,v in p.items()}; v={k:np.zeros_like(x) for k,x in p.items()}
    for t in range(1,epochs+1):
        Z=P@p['W1']+p['b1']; A=np.maximum(Z,0); S=A@p['W2']+p['b2']   # N,12,2
        S2=S.transpose(0,2,1).reshape(N,24); S2=S2-S2.max(1,keepdims=True); E=np.exp(S2); Pr=E/E.sum(1,keepdims=True)
        G=Pr.copy(); G[np.arange(N),y]-=1; G*=sw[:,None]; G=G.reshape(N,2,12).transpose(0,2,1)  # N,12,2
        g={'W2':np.einsum('nkh,nkm->hm',A,G)+l2*p['W2'],'b2':G.sum((0,1))}
        dA=G@p['W2'].T; dZ=dA*(Z>0)
        g['W1']=np.einsum('nkd,nkh->dh',P,dZ)+l2*p['W1']; g['b1']=dZ.sum((0,1))
        for k in p:
            m[k]=0.9*m[k]+0.1*g[k]; v[k]=0.999*v[k]+0.001*g[k]**2
            p[k]-=lr*(m[k]/(1-0.9**t))/(np.sqrt(v[k]/(1-0.999**t))+1e-8)
    return p
def predict_mlp(P,p,mbias=0.0):
    S=np.maximum(P@p['W1']+p['b1'],0)@p['W2']+p['b2']; S[:,:,0]+=mbias
    S2=S.transpose(0,2,1).reshape(len(P),24); i=S2.argmax(1); return i%12,i//12
if __name__=='__main__':
    Rt,Ft,Ct,Gt=load('feat-train2.tsv')
    grp=['/'.join(g.split('/')[:7]) for g in Gt]; ug=sorted(set(grp)); random.Random(1).shuffle(ug); val=set(ug[:len(ug)//5])
    iv=np.array([g in val for g in grp])
    kinds={'full':{'blocks':['full']},'full+roots':{'blocks':['full','roots']},'f+r+s+e':{'blocks':['full','roots','start','end']},
           'all':{'blocks':['full','bass','roots','start','end','lowest'],'chords':1}}
    for name in sys.argv[1].split(','):
        Pt=Phi(Ft,kinds[name])
        for H in (8,24):
            for l2 in (1e-3,1e-2):
                p=train_mlp(Rt[~iv],Pt[~iv],H=H,l2=l2,bal=0.5)
                tr=score(Rt[~iv],*predict_mlp(Pt[~iv],p),[])
                for mb in (0.0,0.5,1.0):
                    vv=score(Rt[iv],*predict_mlp(Pt[iv],p,mb),[])
                    print('%-10s H%-3d l2 %g mb %.1f VAL %s  (train rel %.1f)'%(name,H,l2,mb,fmt(vv),tr['rel']),flush=True)
