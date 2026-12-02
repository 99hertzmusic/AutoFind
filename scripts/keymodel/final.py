from mlp import *
Rt,Ft,Ct,Gt=load('feat-train2.tsv'); Rb,Fb,Cb,_=load('feat-bench.tsv'); Rh,Fh,Ch,_=load('feat-holdout2.tsv')
kind={'blocks':['full','roots']}
Pt,Pb,Ph=Phi(Ft,kind),Phi(Fb,kind),Phi(Fh,kind)
models=[train_mlp(Rt,Pt,H=8,l2=1e-3,bal=0.5,seed=s) for s in range(5)]
def pred_ens(P,mb=0.0):
    S=sum(np.maximum(P@p['W1']+p['b1'],0)@p['W2']+p['b2'] for p in models)/len(models); S[:,:,0]+=mb
    S2=S.transpose(0,2,1).reshape(len(P),24); i=S2.argmax(1); return i%12,i//12
for name,R,P,C in (('BENCH (same 400)',Rb,Pb,Cb),('HOLDOUT2 (%d, new packs)'%len(Rh),Rh,Ph,Ch)):
    o=score(R,*pred_ens(P),C); print(name,fmt(o)); print('   ',{c:'%.0f%% (%d)'%v for c,v in sorted(o['cats'].items())})
json.dump({k:{kk:vv.tolist() for kk,vv in p.items()} for k,p in enumerate(models)},open('model.json','w'))
