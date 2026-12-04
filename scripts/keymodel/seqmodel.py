# Sequence key model (the one that ships): per-frame note-salience + bass-root chroma, rotated per candidate home note,
# two 1-D convolutions over time, energy-weighted mean + max pooling, small MLP -> major / minor score per candidate.
import torch, torch.nn as nn, numpy as np, pickle, sys, json
torch.set_num_threads(int(__import__('os').environ.get('TT','3')))
# frame columns: sal 12, roots 12, loudness weight, onset, sounding (AutoFindBench frames)
def rot_idx():
    idx=np.zeros((12,27),np.int64)
    for k in range(12):
        idx[k,:12]=(np.arange(12)+k)%12; idx[k,12:24]=12+(np.arange(12)+k)%12; idx[k,24:]=[24,25,26]
    return torch.tensor(idx)
RI=rot_idx()
class Net(nn.Module):
    def __init__(s,H=24,k1=5,k2=1):
        super().__init__(); D=27; s.k1=k1; s.k2=k2; s.H=H
        s.c1=nn.Conv1d(D,H,k1,padding=k1//2); s.c2=nn.Conv1d(H,H,k2,padding=k2//2)
        s.g1=nn.Linear(2*H,H); s.g2=nn.Linear(H,2)
    def forward(s,x):  # x: B,T,27 (sal, roots, fw, onset, valid); valid=0 rows are silence/padding
        B,T,_=x.shape; v=x[:,:,26]
        xr=x[:,:,RI]                                   # B,T,12,27
        a=xr[...,:12]; b=xr[...,12:24]
        a=(a/a.sum(-1,keepdim=True).clamp_min(1e-6)-1/12)*v[:,:,None,None]
        b=(b/b.sum(-1,keepdim=True).clamp_min(1e-6)-1/12)*v[:,:,None,None]
        z=torch.cat([a,b,xr[...,24:]],-1)              # B,T,12,27
        z=z.permute(0,2,3,1).reshape(B*12,27,T)
        h=torch.relu(s.c2(torch.relu(s.c1(z))))        # B*12,H,T
        vm=v[:,None,:].repeat(1,12,1).reshape(B*12,1,T)
        w=vm*z[:,24:25].clamp_min(0)
        mean=(h*w).sum(2)/w.sum(2).clamp_min(1e-6)
        mx=(h*vm-1e4*(1-vm)).max(2).values
        return s.g2(torch.relu(s.g1(torch.cat([mean,mx],1)))).reshape(B,12,2)
def batchify(X,idx,crop=None,roll=False,rng=None):
    seqs=[]
    for i in idx:
        x=X[i]
        if roll and len(x)>1: x=np.roll(x,rng.integers(len(x)),0)
        if crop and len(x)>crop: s0=rng.integers(len(x)-crop+1); x=x[s0:s0+crop]
        seqs.append(x)
    T=max(len(x) for x in seqs); out=np.zeros((len(seqs),T,27),np.float32)
    for j,x in enumerate(seqs): out[j,:len(x)]=x
    return torch.tensor(out)
def fit(X,R,idx,epochs=40,H=24,k1=5,k2=1,lr=3e-3,wd=1e-3,seed=0,bal=0.5,crop=54):
    torch.manual_seed(seed); rng=np.random.default_rng(seed); net=Net(H,k1,k2)
    opt=torch.optim.AdamW(net.parameters(),lr=lr,weight_decay=wd)
    # minor = 2: the file name gave the home note but not major / minor -> the loss is on either mode of that note
    part=torch.tensor(R[:,1]==2); y=torch.tensor(np.where(R[:,1]==2,R[:,0],R[:,1]*12+R[:,0]))
    nm=np.bincount(R[idx,1],minlength=3)[:2]; w=(len(idx)/(2*np.maximum(nm,1)))**bal
    cw=torch.tensor(np.append(w,1.0),dtype=torch.float32)
    sched=torch.optim.lr_scheduler.OneCycleLR(opt,max_lr=lr,total_steps=epochs*((len(idx)+63)//64))
    for ep in range(epochs):
        p=rng.permutation(idx)
        for b in range(0,len(p),64):
            bi=p[b:b+64]; x=batchify(X,bi,crop=crop,roll=True,rng=rng)
            o=net(x).permute(0,2,1).reshape(len(bi),24)
            lp=torch.log_softmax(o,1); yb=y[bi]; ar=torch.arange(len(bi))
            nll=torch.where(part[bi],-torch.logaddexp(lp[ar,yb],lp[ar,(yb+12)%24]),-lp[ar,yb])
            loss=(nll*cw[R[bi,1]]).mean()
            opt.zero_grad(); loss.backward(); opt.step(); sched.step()
    return net
def predict(net,X,idx):
    net.eval(); out=[]
    with torch.no_grad():
        for i in idx: out.append(net(batchify(X,[i])).numpy()[0])
    net.train(); return np.array(out)
def export(net):
    return {k:v.detach().numpy().astype(np.float64).tolist() for k,v in net.state_dict().items()}
