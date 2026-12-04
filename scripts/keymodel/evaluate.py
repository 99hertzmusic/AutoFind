# Test-set numbers from the plugin's own output (AutoFindBench frames dumps), and a check that the C++ model gives exactly
# what the Python reference gives for every loop. usage: evaluate.py model.json [list names...]
import sys,numpy as np
from seqref import load_model, forward, pick, cpp_scores
from data import load
from metrics import pair_from_S, report
M,nets=load_model(sys.argv[1]); mb=M['majorBias']
for name in sys.argv[2:] or ['bench','holdout2']:
    X,R,C,G,P,cpp=load(name); S=[];bad=0
    for x,(s,r,m) in zip(X,cpp):
        Sr=forward(nets,x); S.append(np.stack([Sr[:12],Sr[12:]],1))
        if pick(Sr,mb)!=(r,m) or abs(cpp_scores(Sr,mb)-s).max()>1e-4: bad+=1
    print(f'{name}: C++ differs from the Python reference on {bad} / {len(R)} loops')
    print(report(R,C,pair_from_S(np.array(S),mb),name)[0])
