# Training loops WITHOUT Apple Loops: every Splice loop (Splice key metadata or a key in the file name) from packs outside
# the benchmark and hold-out, + Sam's own packs (Desktop/Sample Packs, Desktop/Business) with a key in the name.
# Bare notes ("_F_") give the home note but not major/minor: kept as root-only labels (minor = 2).
import re, os, sqlite3, collections
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),"gather.py")).read(); exec(src[:src.index('bench=set')])   # label(), DRUM, cat(), NOTES
W=r'(?:^|[^a-z])(?:%s)(?:s)?(?=$|[^a-z])'
DRUM2=re.compile(W%'drum|kick|kik|snare|clap|hat|hihat|hi-hat|hh|perc|percussion|top|shaker|ride|crash|cymbal|tom|fill|909|one.?shot|oneshot|hit|fx|sfx|riser|sweep|impact|spoken|noise|build|buildup|uplifter|downlifter|break|groove|beat|loop kit|snap|rim|conga|bongo|tamb|tambourine|cowbell',re.I)
def bare_label(name):
    for x in bare.finditer(name):
        L,acc=(x.group(2),x.group(3)) if x.group(2) else (x.group(4),x.group(5))
        k=(L+acc).lower()
        if k in NOTES: return NOTES[k]
    m=re.search(r'(?:^|[_\-\s\(\[])([A-G])([#b]?)(?:$|[_\-\s\)\]\.])',name)
    return None
bench=set(l.split('\t')[0] for l in open('bench.tsv'))
hold=[l.rstrip('\n').split('\t') for l in open('holdout2.tsv')]
holdGroups=set(h[6].strip() for h in hold)
holdKeys=set((os.path.basename(h[0]).lower(),os.path.getsize(h[0])) for h in hold)|set((os.path.basename(p).lower(),os.path.getsize(p)) for p in bench if os.path.exists(p))
holdNames=set(os.path.splitext(os.path.basename(h[0]))[0].lower() for h in hold)|set(os.path.splitext(os.path.basename(p))[0].lower() for p in bench)
db=sqlite3.connect('sounds_now.db')
packOf={p:pk for p,pk in db.execute("select local_path,pack_uuid from samples") if p}
benchPacks=set(packOf.get(p) for p in bench)
stype={p:st for p,st in db.execute("select local_path,sample_type from samples") if p}
dblab={}
for p,key,ch,st in db.execute("select local_path,audio_key,chord_type,sample_type from samples"):
    if p and key and ch in ('major','minor') and st=='loop': dblab[p]=(NOTES[key.lower()],1 if ch=='minor' else 0)
out=[]; seen=set(); why=collections.Counter()
for p in open('allwav2.txt'):
    p=p.strip(); low=p.lower()
    splice='/Splice/sounds/' in p
    if not (splice or '/Desktop/Sample Packs/' in p or '/Desktop/Business/' in p): continue
    if '/plugins/' in low or 'apple loops' in low or '.logicx' in low: continue
    rel=p.split('/Splice/sounds/packs/')[-1] if splice else p.split('/Desktop/')[-1]
    look=os.path.basename(p)
    if DRUM2.search(look.lower()): why['drum']+=1; continue
    if splice and stype.get(p,'loop')!='loop': why['one-shot']+=1; continue
    name=os.path.splitext(os.path.basename(p))[0]
    try: sz=os.path.getsize(p)
    except OSError: continue
    if sz<120000: why['small']+=1; continue
    if splice:
        if p in bench or packOf.get(p) in benchPacks: why['bench pack']+=1; continue
        grp='splice:'+str(packOf.get(p) or rel.split('/')[0])
    else:
        grp='local:'+'/'.join(p.split('/')[4:7])
    if grp in holdGroups: why['hold-out pack']+=1; continue
    if (name.lower()+os.path.splitext(p)[1].lower(),sz) in holdKeys or (os.path.basename(p).lower(),sz) in holdKeys or name.lower() in holdNames: why['copy of a test file']+=1; continue
    lab=(dblab.get(p) if splice else None) or label(name)
    if lab and lab[0] is not None: r,m=lab
    else:
        b=bare_label(name)
        if b is None: why['no key']+=1; continue
        r,m=b,2
    k=(name.lower(),sz)
    if k in seen: why['duplicate']+=1; continue
    seen.add(k); out.append((p,r,m,cat(p),grp))
print(len(out),why); print('mode',collections.Counter(o[2] for o in out)); print('src',collections.Counter(o[4].split(':')[0] for o in out))
with open('train4.tsv','w') as f:
    for o in out: f.write(f"{o[0]}\tkey\t{o[1]}\t{o[2]}\t0\t{o[3]}\t{o[4]}\n")
old=set(l.split('\t')[0] for l in open('train2.tsv')); print('new vs train2:',sum(o[0] not in old for o in out),'train2 kept:',sum(o[0] in old for o in out),'of',len(old))
