# model.json (from final.py) -> Source/KeyModel.h
import json, sys, numpy as np
M=json.load(open(sys.argv[1] if len(sys.argv)>1 else 'model.json'))
def arr(a,ind='        '):
    a=np.array(a)
    if a.ndim==1: return '{ '+', '.join('%.6ff'%x for x in a)+' }'
    return '{\n'+',\n'.join(ind+'{ '+', '.join('%.6ff'%x for x in r)+' }' for r in a)+' }'
hdr=open(sys.argv[2]).read().split('    static const Net nets[numNets] = {')[0] if len(sys.argv)>2 else None
out=[]
for k in sorted(M,key=int):
    p=M[k]; out.append('      { '+arr(p['W1'],'          ')+',\n        '+arr(p['b1'])+',\n        '+arr(p['W2'],'          ')+',\n        '+arr(p['b2'])+' },')
print('\n'.join(out))
