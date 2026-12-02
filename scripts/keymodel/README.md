Key model training (dev only, needs numpy). Audio is referenced by path; nothing is copied.
1. `gather.py` (run next to a copy of Splice's sounds.db, bench.tsv and a list of local WAVs `allwav.txt`): labelled loops
   from packs NOT in the benchmark -> train2.tsv + holdout2.tsv (a second test set, other packs). Labels: Splice's own, or
   an explicit key + mode in the file name (a bare note is ignored: it doesn't say major or minor).
2. `AutoFindBench chroma <list.tsv> <feat.tsv>` for each list (features from the plugin's own detector).
3. `mlp.py` / `pair.py`: sweeps with a pack-wise validation split; `final.py` trains the 5-net ensemble (model.json).
4. `export.py` writes Source/KeyModel.h.
