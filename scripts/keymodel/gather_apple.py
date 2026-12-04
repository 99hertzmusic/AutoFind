# Extra TRAINING loops from Logic's Apple Loops library (the two test sets are untouched): every loop the Logic loops
# database gives a major or minor key, drums / percussion skipped. Run next to a COPY of
# ~/Music/Audio Music Apps/Databases/LogicLoopsDatabaseV11.db (named loops.db). Writes train3extra.tsv.
import sqlite3, os, collections, urllib.parse
CAT={'bass':'bass','keyboards':'keys','guitars':'guitar','vocals':'vocal','strings':'orchestral','horn/wind':'orchestral','mallets':'keys','synths':'synth'}
out=[]
L=sqlite3.connect('loops.db')
q="""select fileURL,key,keyType,k.instrumentType,k.instrumentSubType from Loops l left join LoopsKeywords k on k.loopId=l.id
     where keyType in (1,2)"""            # 1 = minor, 2 = major (checked against the loops' own CAF metadata); 3/4 = neither/both
for url,key,kt,inst,sub in L.execute(q):
    p=urllib.parse.unquote(url.replace('file://',''))
    if not os.path.exists(p): continue
    it=(inst or '').lower()
    if it in ('drums','percussion') or (it in ('sound effects','other instrument','') and not sub): continue
    rel=p.split('/Apple Loops/')[1]; pack=rel.split('/')[1 if rel.startswith('z_') else 0]
    out.append((p,key%12,1 if kt==1 else 0,CAT.get(it,'other'),'apple:'+pack))
print(len(out),collections.Counter((o[2],o[3]) for o in out))
with open('train3extra.tsv','w') as f:
    for o in out: f.write(f"{o[0]}\tkey\t{o[1]}\t{o[2]}\t0\t{o[3]}\t{o[4]}\n")
