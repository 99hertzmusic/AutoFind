import re, os, sqlite3, collections, random
NOTES={'c':0,'c#':1,'db':1,'d':2,'d#':3,'eb':3,'e':4,'f':5,'f#':6,'gb':6,'g':7,'g#':8,'ab':8,'a':9,'a#':10,'bb':10,'b':11}
SEP=r'[_\-\s\(\[,\.]'
rx=re.compile(r'(?:^|'+SEP+r')([A-G])([#b]?)(?:m|min|minor|maj|major)?(\d)?(?=$|'+SEP+r'|\))')
TYPES=[('808',r'808'),('kick',r'kick|bd\b|bassdrum'),('clap',r'clap'),('snare',r'snare|\bsd\b|rim'),('tom',r'\btom'),('perc',r'perc|conga|bongo|shaker|tamb|cowbell|block|clave')]
def typ(s):
    s=s.lower()
    for t,p in TYPES:
        if re.search(p,s): return t
    return None
out=[];seen=set()
db=sqlite3.connect('sounds.db')
lab={p:NOTES[k.lower()] for p,k in db.execute("select local_path,audio_key from samples where sample_type='oneshot' and audio_key!=''") if p}
paths=[l.strip() for l in open('allwav.txt')]
for root,_,fs in os.walk(os.path.expanduser('~/Splice/sounds/packs')):
    paths+= [os.path.join(root,f) for f in fs if f.lower().endswith(('.wav','.aif','.aiff'))]
for p in paths:
    if 'TO CHECK' in p or '/build' in p or '/archive/' in p: continue
    name=os.path.splitext(os.path.basename(p))[0]
    t=typ(name) or typ(os.path.dirname(p).split('/')[-1])
    if not t: continue
    if re.search(r'(?i)loop|\d{2,3}\s*bpm|_\d{2,3}_', name): continue
    pc=lab.get(p)
    if pc is None:
        m=None
        for x in rx.finditer(name): m=x
        if not m: continue
        k=(m.group(1)+m.group(2)).lower()
        if k not in NOTES: continue
        pc=NOTES[k]
    try: sz=os.path.getsize(p)
    except: continue
    if (name.lower(),sz) in seen: continue
    seen.add((name.lower(),sz))
    grp='/'.join(p.split('/')[4:7])
    out.append((p,pc,t,grp))
print(len(out),collections.Counter(o[2] for o in out))
with open('hits.tsv','w') as f:
    for o in out: f.write('%s\t%d\t%s\t%s\n'%o)
