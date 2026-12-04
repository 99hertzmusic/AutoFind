Key model training (dev only, needs numpy + torch). Audio is referenced by path; nothing is copied or committed.

1.2 (sequence model, Source/KeyModel.h):
1. Lists (path, set, root, minor, bpm, category, pack group):
   - `gather.py` (next to a copy of Splice's sounds.db, bench.tsv and `allwav.txt`): Splice + Sam's sample-pack loops from packs
     NOT in the benchmark -> train2.tsv + holdout2.tsv (the second test set, other packs). Labels: Splice's own, or an explicit
     key + mode in the file name (a bare note is ignored).
   - `gather_apple.py` (next to a copy of ~/Music/Audio Music Apps/Databases/LogicLoopsDatabaseV11.db): Logic's Apple Loops with a
     major / minor key (keyType 1 = minor, 2 = major; drums skipped) -> train3extra.tsv. Training only.
2. `AutoFindBench frames <list.tsv> fr-<list>.bin` for each list: the plugin's own per-frame model input (and its answer).
3. `cv_seq.py H,k1,k2,seed,epochs`: pack-wise 5-fold cross-validation on the training loops (all decisions are made here).
4. `train_seq.py 24,5,1,40,5 0.75 model.json`, then `seqexport.py model.json ../../Source/KeyModel.h`.
5. `evaluate.py model.json bench holdout2`: test-set numbers + check that the C++ answer = the Python reference on every loop.
   `golden.py model.json` prints the numbers for AutoFindTest's "key model = Python reference" check (Test/Main.cpp).

1.0.1 (summary-chroma MLP, replaced): train.py / mlp.py / pair.py / final.py / export.py on `AutoFindBench chroma` features.
