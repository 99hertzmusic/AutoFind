# Golden numbers for AutoFindTest's "key model = Python reference" check: a fixed synthetic frame sequence through the model.
import sys,numpy as np
from seqref import load_model, forward, pick, cpp_scores
def frames():
    T=24; X=np.zeros((T,27),np.float32)
    for t in range(T):
        if t%7==3: continue
        for i in range(12):
            X[t,i]=np.float32(0.5+0.5*np.sin(0.7*t+1.3*i)); X[t,12+i]=np.float32(max(0.0,np.sin(0.9*t+2.1*i)))
        X[t,24]=np.float32(0.6+0.3*np.sin(0.5*t)); X[t,25]=np.float32(1.5 if t%4==0 else 0.0); X[t,26]=1
    return X
if __name__=='__main__':
    M,nets=load_model(sys.argv[1]); S=forward(nets,frames()); r,m=pick(S,M['majorBias'])
    print('root',r,'minor',m); print(', '.join('%.6ff'%v for v in cpp_scores(S,M['majorBias'])))
