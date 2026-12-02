#!/usr/bin/env python3
"""Builds the AutoFind detection benchmark list from Sam's Splice library (paths only: no audio is copied).

Reads a COPY of Splice's sounds.db (key + BPM labels), keeps loops that are on disk, and picks a spread
across genres / instruments (capped per pack so one pack can't dominate). Writes a TSV:
    path <tab> set(key|bpm|both) <tab> root(0-11 or -1) <tab> minor(0/1/-1) <tab> bpm <tab> category <tab> tags
Usage: benchmark_list.py <sounds.db copy> <out.tsv> [keyCount=400] [bpmCount=400]
Also writes <out>-train.tsv: every other labelled melodic loop from packs NOT in the benchmark (used to fit the
key profiles, so the benchmark never sees a pack the profiles were fitted on).
"""
import os, random, sqlite3, sys, collections

NOTES = {'c':0,'c#':1,'db':1,'d':2,'d#':3,'eb':3,'e':4,'f':5,'f#':6,'gb':6,'g':7,'g#':8,'ab':8,'a':9,'a#':10,'bb':10,'b':11}
DRUM_TAGS = ('drums','percussion','tops','hats','kicks','claps','grooves','fills','beats','shakers','snares')

def category(tags):
    t = set(x.strip() for x in (tags or '').split(','))
    if t & set(DRUM_TAGS) and not (t & {'synth','keys','piano','bass','chords','vocals','guitar'}): return 'drums'
    if t & {'piano','keys','electric piano','rhodes','organ','chords'}: return 'keys'
    if t & {'bass','808','sub'}: return 'bass'
    if t & {'guitar','electric guitar','acoustic guitar'}: return 'guitar'
    if t & {'strings','brass','orchestral','flute','sax','horns'}: return 'orchestral'
    if t & {'vocals','vocal'}: return 'vocal'
    if t & {'synth','leads','pads','arps','plucks','stabs'}: return 'synth'
    return 'other'

def main():
    db, out = sys.argv[1], sys.argv[2]
    nKey = int(sys.argv[3]) if len(sys.argv) > 3 else 400
    nBpm = int(sys.argv[4]) if len(sys.argv) > 4 else 400
    rows = sqlite3.connect(db).execute(
        "select local_path, bpm, audio_key, chord_type, tags, pack_uuid from samples where sample_type='loop'").fetchall()
    rows = [r for r in rows if r[0] and os.path.exists(r[0])]
    rnd = random.Random(99)
    rnd.shuffle(rows)
    caps_key = {'keys':90,'synth':90,'vocal':110,'bass':50,'guitar':30,'orchestral':20,'other':30}
    caps_bpm = {'drums':200,'keys':40,'synth':50,'vocal':60,'bass':30,'guitar':10,'orchestral':10,'other':20}
    perPack = collections.Counter(); keyCat = collections.Counter(); bpmCat = collections.Counter()
    chosen = {}
    for path, bpm, key, chord, tags, pack in rows:
        cat = category(tags)
        root = NOTES.get((key or '').lower(), -1)
        minor = 1 if chord == 'minor' else 0 if chord in ('major','maj') else -1
        wantKey = root >= 0 and minor >= 0 and cat != 'drums' and keyCat[cat] < caps_key.get(cat,0) and sum(keyCat.values()) < nKey
        wantBpm = (bpm or 0) > 0 and bpmCat[cat] < caps_bpm.get(cat,0) and sum(bpmCat.values()) < nBpm
        if not (wantKey or wantBpm) or perPack[pack] >= 6: continue
        perPack[pack] += 1
        if wantKey: keyCat[cat] += 1
        if wantBpm: bpmCat[cat] += 1
        s = 'both' if wantKey and wantBpm else 'key' if wantKey else 'bpm'
        chosen[path] = (s, root if wantKey else -1, minor if wantKey else -1, bpm if wantBpm else 0, cat, (tags or '').replace('\t',' '))
    with open(out, 'w') as f:
        for p, (s, r, m, b, c, t) in chosen.items():
            f.write(f"{p}\t{s}\t{r}\t{m}\t{b}\t{c}\t{t}\n")
    usedPacks = set(pack for path, bpm, key, chord, tags, pack in rows if path in chosen)
    with open(out.replace('.tsv', '') + '-train.tsv', 'w') as f:
        nTrain = 0
        for path, bpm, key, chord, tags, pack in rows:
            cat = category(tags); root = NOTES.get((key or '').lower(), -1)
            minor = 1 if chord == 'minor' else 0 if chord in ('major','maj') else -1
            if pack in usedPacks or root < 0 or minor < 0 or cat == 'drums': continue
            f.write(f"{path}\tkey\t{root}\t{minor}\t{bpm or 0}\t{cat}\t{(tags or '').replace(chr(9),' ')}\n"); nTrain += 1
    print('train set', nTrain, 'loops from', len(set(r[5] for r in rows) - usedPacks), 'other packs')
    print('key set', sum(keyCat.values()), dict(keyCat))
    print('bpm set', sum(bpmCat.values()), dict(bpmCat))

if __name__ == '__main__':
    main()
