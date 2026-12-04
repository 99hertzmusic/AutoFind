# Loads a labelled list (path, set, root, minor, bpm, category, group) + its AutoFindBench "frames" dump.
import numpy as np, struct
def read_list(path):
    rows=[]
    for l in open(path):
        t=l.rstrip('\n').split('\t'); rows.append(dict(path=t[0],root=int(t[2]),minor=int(t[3]),cat=t[5],grp=t[6].strip() if len(t)>6 else ''))
    return rows
def read_frames(path):
    """AutoFindBench frames list.tsv out.bin -> {list index: (T x 27 frames, 24 C++ scores, C++ root, C++ minor)}"""
    d=open(path,'rb').read(); i=0; out={}
    while i<len(d):
        idx,T=struct.unpack_from('<ii',d,i); i+=8
        X=np.frombuffer(d,np.float32,T*27,i).reshape(T,27).copy(); i+=4*T*27
        S=np.frombuffer(d,np.float32,24,i).copy(); i+=96
        r,m=struct.unpack_from('<ii',d,i); i+=8
        out[idx]=(X,S,r,m)
    return out
def load(name):
    """name.tsv + fr-name.bin -> X (list of T x 27), R (N x 2 root, minor), categories, pack groups, paths, C++ outputs"""
    rows=read_list(f'{name}.tsv'); fr=read_frames(f'fr-{name}.bin'); X=[];R=[];C=[];G=[];P=[];cpp=[]
    for i,(x,s,r,m) in sorted(fr.items()):
        if len(x)==0: continue   # too short / silent: the plugin can't read a key from it either
        X.append(x); R.append((rows[i]['root'],rows[i]['minor'])); C.append(rows[i]['cat'])
        G.append(rows[i]['grp'] or '/'.join(rows[i]['path'].split('/')[:7])); P.append(rows[i]['path']); cpp.append((s,r,m))
    return X,np.array(R),C,G,P,cpp
