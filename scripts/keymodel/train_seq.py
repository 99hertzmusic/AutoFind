# Trains the shipped key model on every training loop -> model.json. usage: train_seq.py H,k1,k2,epochs,nets majorBias out.json
import sys,json,numpy as np
from seqmodel import fit, export
from data import load
H,k1,k2,ep,NS=[int(x) for x in sys.argv[1].split(',')]; MB=float(sys.argv[2]); out=sys.argv[3]
X,R,*_=load('train4'); idx=np.arange(len(R))   # Splice + Sam's packs (see gather_all.py); no Apple Loops
nets=[export(fit(X,R,idx,H=H,k1=k1,k2=k2,seed=100+s,epochs=ep)) for s in range(NS)]
json.dump({'nets':nets,'H':H,'k1':k1,'k2':k2,'D':27,'majorBias':MB,'nTrain':int(len(R)),'nMajor':int((R[:,1]==0).sum()),'nRootOnly':int((R[:,1]==2).sum())},open(out,'w'))
