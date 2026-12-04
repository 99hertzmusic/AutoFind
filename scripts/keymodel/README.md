Key model training (dev only, needs numpy + torch). Audio is referenced by path; nothing is copied or committed.

1.2 (sequence model, Source/KeyModel.h):
1. Lists (path, set, root, minor, bpm, category, pack group):
   - `gather.py` (next to a copy of Splice's sounds.db, bench.tsv and `allwav.txt`): Splice + Sam's sample-pack loops from packs
     NOT in the benchmark -> train2.tsv + holdout2.tsv (the second test set, other packs). Labels: Splice's own, or an explicit
     key + mode in the file name (a bare note is ignored).
   - `gather_all.py` (same folder, plus `allwav2.txt` = every WAV/AIFF/FLAC under ~/Splice, ~/Desktop/Sample Packs,
     ~/Desktop/Business): EVERY loop with Splice key metadata or a key in its file name, from packs in neither test set (packs
     of the benchmark and the hold-out are skipped, and so is any copy of a test file) -> train4.tsv (the 1.2.1 training list).
     A bare note in the name ("_F_") is kept as a home-note-only label (minor = 2; the loss covers both modes of that note).
   - Apple Loops (Logic's library) are NOT used: their licence covers making music, not training a model we sell.
2. `AutoFindBench frames <list.tsv> fr-<list>.bin` for train4, bench, holdout2: the plugin's own per-frame model input (and its answer).
3. `cv_seq.py H,k1,k2,seed,epochs train4`: pack-wise 5-fold cross-validation on the training loops (all decisions are made here).
4. `train_seq.py 24,5,1,40,5 0.75 model.json`, then `seqexport.py model.json ../../Source/KeyModel.h`.
5. `evaluate.py model.json bench holdout2`: test-set numbers + check that the C++ answer = the Python reference on every loop.
   `golden.py model.json` prints the numbers for AutoFindTest's "key model = Python reference" check (Test/Main.cpp).

1.0.1 (summary-chroma MLP, replaced): train.py / mlp.py / pair.py / final.py / export.py on `AutoFindBench chroma` features.
