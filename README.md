# AutoFind

Key + tempo finder that moves audio into the song's key. Audio effect: VST3 and AU (`aufx AFnd Hz99`) on macOS, VST3 on Windows. Built with [JUCE](https://juce.com) 8.

- **On a track:** LEARN listens (about 20 s of audio), shows the KEY (with how sure), the Camelot code and the BPM, works out the smallest shift into the SONG key (-6..+5 semitones; a relative key counts as a match) and, with the upgrade, pitch-shifts the track live. Tempo is shown, not changed.
- **Drop a sample** (WAV / AIFF / FLAC, or a Logic region via file promises): reads its key + tempo (file-name hints win when the audio agrees), and with the upgrade plays it in the song key at the song tempo (or half / double, whichever is closest), locked to the host bars, in place of the track input. DRAG WAV OUT exports it (also saved to `~/Music/99Hertz/AutoFind`).
- **Song key:** picker (12 roots x major / minor), or LEARN SONG KEY from the side chain (upgrade). RELATIVE, NUDGE (+-12) and VOCAL (formant-keeping) options.

Free vs upgrade lives in `Source/Features.h`. Licence product id `autofind` (not on the server allowlist yet).

Copyright (c) 2026 99 Hertz Limited

## Licence

AutoFind is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License version 3 (AGPLv3). See [LICENSE](LICENSE).

Third-party parts:

- **JUCE** 8.0.13, used under its AGPLv3 open-source licence. Not included in this repo; CMake downloads it at build time.
- **Signalsmith Stretch** 1.4.0 and **Signalsmith Linear** 0.6.4 (`ThirdParty/`), MIT licence (texts in each folder). Vendored unchanged.
- **TweetNaCl** (`Source/Licence/tweetnacl.c`, `tweetnacl.h`), public domain.
- **Barlow Condensed** and **Share Tech Mono** fonts (`Resources/Fonts/`), SIL Open Font License 1.1.
- Key profiles used as benchmark baselines (EDMA, bgate, braw, Temperley, Krumhansl, Shaath) are the published numbers as listed in Essentia's `key.cpp`. The shipped key model is our own, fitted on Sam's Splice loops (labels only; no audio is in this repo).

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target AutoFind_VST3 AutoFind_AU
```

Tests: `-DAUTOFIND_BUILD_TEST=ON`, then `AutoFindTest <outdir>` (everything, UI snapshots to `<outdir>`), `AutoFindTest bench <list.tsv> <outdir>` (detection benchmark; make the list with `scripts/benchmark_list.py <copy of Splice sounds.db> <out.tsv>`), `AutoFindTest abrender ...` (A/B renders).
`-DAUTOFIND_BENCH_ONLY=ON` builds just the detector + `AutoFindBench` for fast tuning.
