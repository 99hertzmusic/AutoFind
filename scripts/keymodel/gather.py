import re, os, sqlite3, collections, random, sys
NOTES={'c':0,'c#':1,'db':1,'d':2,'d#':3,'eb':3,'e':4,'f':5,'f#':6,'gb':6,'g':7,'g#':8,'ab':8,'a':9,'a#':10,'bb':10,'b':11}
SEP=r'[_\-\s\(\[,\.]'
explicit=re.compile(r'(?:^|'+SEP+r')([A-Ga-g])([#b]?)\s*(m|min|minor|maj|major)(?=$|'+SEP+r'|\))',re.I)
bare=re.compile(r'(?:^|'+SEP+r')(\d{2,3})\s*(?:bpm)?\s*[_\-\s,]\s*([A-G])([#b]?)(?=$|[_\-\s\)\]\.,])|(?:^|'+SEP+r')([A-G])([#b]?)\s*[_\-\s,]\s*(\d{2,3})\s*(?:bpm)?(?=$|[_\-\s\)\]\.,])')
DRUM=re.compile(r'(?i)drum|kick|snare|clap|hat|perc|top|shaker|ride|crash|cymbal|tom|fill|909|808 kit|one.?shot|oneshot|\bhit\b|stab|fx|riser|sweep|impact|spoken|noise|build')
def label(name):
    m=None
    for x in explicit.finditer(name): m=x
    if m:
        k=(m.group(1)+m.group(2)).lower()
        if m.group(2)=='' or k in NOTES:
            mode=m.group(3).lower()
            if mode=='m' and m.group(3)=='M': return None
            return NOTES.get(k), 1 if mode in ('m','min','minor') else 0
    for x in bare.finditer(name):
        L,acc=(x.group(2),x.group(3)) if x.group(2) else (x.group(4),x.group(5))
        k=(L+acc).lower()
        pass  # a bare note says the root, not major or minor: not used as a label
    return None
def cat(path):
    s=path.lower()
    for c,keys in (('bass',('bass','sub','808','reese')),('vocal',('vocal','vox','acapella','adlib','chop','hook','topline')),
                   ('keys',('piano','keys','chord','organ','rhodes','pad','epiano')),('guitar',('guitar',)),
                   ('synth',('synth','lead','arp','pluck','melod','bell'))):
        if any(k in s for k in keys): return c
    return 'other'
bench=set(l.split('\t')[0] for l in open('bench.tsv'))
benchPacks=set()
db=sqlite3.connect('sounds.db')
for p,pk in db.execute("select local_path,pack_uuid from samples"):
    if p in bench: benchPacks.add(pk)
packOf={p:pk for p,pk in db.execute("select local_path,pack_uuid from samples") if p}
dblab={}
for p,key,ch,st in db.execute("select local_path,audio_key,chord_type,sample_type from samples"):
    if p and key and ch in ('major','minor','maj') and st=='loop': dblab[p]=(NOTES[key.lower()],1 if ch=='minor' else 0)
out=[]; seen=set()
for p in open('allwav.txt'):
    p=p.strip()
    if not ('/Desktop/Sample Packs/' in p or '/Desktop/Business/Products/' in p): continue
    name=os.path.splitext(os.path.basename(p))[0]
    if DRUM.search(p.split('/Sample Packs/')[-1].split('/Products/')[-1]): continue
    lab=label(name)
    if not lab or lab[0] is None: continue
    sz=os.path.getsize(p)
    if sz<200000 or (name.lower(),sz) in seen: continue
    seen.add((name.lower(),sz))
    parts=p.split('/'); grp='/'.join(parts[4:7])
    out.append((p,lab[0],lab[1],cat(p),'local:'+grp))
# Splice files on disk not in benchmark packs (db labels first, else the file name)
for root,_,files in os.walk(os.path.expanduser('~/Splice/sounds/packs')):
    for f in files:
        if not f.lower().endswith(('.wav','.aif','.aiff')): continue
        p=os.path.join(root,f)
        if p in bench or packOf.get(p) in benchPacks: continue
        if DRUM.search(f): continue
        lab=dblab.get(p) or label(os.path.splitext(f)[0])
        if not lab or lab[0] is None: continue
        if os.path.getsize(p)<200000: continue
        grp=packOf.get(p) or root.split('/packs/')[-1].split('/')[0]
        out.append((p,lab[0],lab[1],cat(p),'splice:'+str(grp)))
c=collections.Counter((o[4].split(':')[0],o[2]) for o in out); print(len(out),c)
print(collections.Counter(o[3] for o in out))
groups=sorted(set(o[4] for o in out)); random.Random(5).shuffle(groups)
# second held-out set: ~20% of the LOCAL packs + ~15% of Splice packs
hold=set(g for g in groups if (g.startswith('local:') and random.Random(hash(g)%1000).random()<0.25) or (g.startswith('splice:') and random.Random(hash(g)%997).random()<0.15))
with open('train2.tsv','w') as ft, open('holdout2.tsv','w') as fh:
    for o in out:
        (fh if o[4] in hold else ft).write(f"{o[0]}\tkey\t{o[1]}\t{o[2]}\t0\t{o[3]}\t{o[4]}\n")
for f in ('train2.tsv','holdout2.tsv'):
    rows=[l.split('\t') for l in open(f)]
    print(f,len(rows),'major',sum(r[3]=='0' for r in rows),'groups',len(set(r[6] for r in rows)))
