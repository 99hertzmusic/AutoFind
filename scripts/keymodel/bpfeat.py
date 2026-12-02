# basic-pitch note features for one list shard: path -> 96 numbers
import sys, os, numpy as np, warnings, logging
warnings.filterwarnings('ignore'); logging.disable(logging.WARNING)
from basic_pitch.inference import predict, Model
from basic_pitch import ICASSP_2022_MODEL_PATH
import soundfile as sf, librosa
model=Model(os.path.join(os.path.dirname(ICASSP_2022_MODEL_PATH),'nmp.onnx'))
lst,shard,nsh,out=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]),sys.argv[4]
rows=[l.rstrip('\n').split('\t') for l in open(lst)]
rows=[r for r in rows if r[1]!='bpm' and int(r[2])>=0 and int(r[3])>=0]
import tempfile
with open(out,'w') as fo:
    for i,r in enumerate(rows):
        if i%nsh!=shard: continue
        p=r[0]
        try:
            y,sr=librosa.load(p,sr=22050,mono=True,duration=30.0)
            if len(y)<sr: continue
            tmp=tempfile.mktemp(suffix='.wav'); sf.write(tmp,y,sr)
            mo,_,notes=predict(tmp,model,onset_threshold=0.5,frame_threshold=0.3,minimum_note_length=80)
            os.remove(tmp)
        except Exception as e:
            print('fail',p,e,file=sys.stderr); continue
        note=mo['note']  # frames x 88 (MIDI 21..108)
        f=np.zeros(12); fb=np.zeros(12); low=np.zeros(12)
        for m in range(88):
            pc=(m+21)%12; f[pc]+=note[:,m].sum()
            if m+21<52: fb[pc]+=note[:,m].sum()
        act=note>0.3
        for t in range(len(note)):
            idx=np.nonzero(act[t])[0]
            if len(idx): low[(idx[0]+21)%12]+=note[t,idx[0]]
        nd=np.zeros(12); first=np.zeros(12); last=np.zeros(12); longest=np.zeros(12)
        if notes:
            ev=sorted(notes,key=lambda n:n[0]); T=max(n[1] for n in ev)
            for s,e,pitch,amp,_ in ev:
                d=e-s; nd[pitch%12]+=d*amp
                if s<1.5: first[pitch%12]+=d*amp
                if e>T-1.5: last[pitch%12]+=d*amp
            for s,e,pitch,amp,_ in sorted(ev,key=lambda n:-(n[1]-n[0]))[:5]: longest[pitch%12]+=1
        v=np.concatenate([f,fb,low,nd,first,last,longest,np.zeros(12)])
        fo.write('\t'.join([p,r[2],r[3],r[5]]+['%.5f'%x for x in v])+'\n'); fo.flush()
