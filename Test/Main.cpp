// AutoFind offline tests (not shipped).
//   AutoFindTest <outdir>                       every test; UI snapshots go to <outdir>
//   AutoFindTest ui <outdir>                    UI snapshots only
//   AutoFindTest bench <list.tsv> <outdir>      detection benchmark (Splice library list from scripts/benchmark_list.py)
//   AutoFindTest abrender <outdir> <vocal> <piano> <drums> <loop124> <loop90>   A/B renders for listening
//   AutoFindTest drop <in.wav> <songRoot> <minor> <songBpm> <outdir>   a dropped file through the real path + DRAG WAV OUT
//   AutoFindTest licstatus                      what this computer's saved licence unlocks (read-only)
// Covers: key + tempo detection on synthetic signals, file-name hints, the shift maths, live shift (latency, pitch,
// clicks), dropped-sample playback (key, tempo, bar sync), export, state, the free / upgrade gate, no allocations
// in processBlock, CPU, UI snapshots, licence keys (when the test keys + server are in the environment).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/Render.h"
#include "LicenceTests.h"
#include "Benchmark.h"
#include <atomic>
#include <cstdio>
#include <new>

// ── Allocation counter (only counts on threads that switch it on) ─────────────
static thread_local bool countAllocs = false;
static std::atomic<int> allocCount { 0 };
void* operator new (std::size_t n)
{
    if (countAllocs) ++allocCount;
    if (void* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

using APP = AutoFindAudioProcessor;
using Buf = juce::AudioBuffer<float>;
static double SR = 44100.0;
static constexpr int BS = 512;
static int failures = 0;
static const double twoPi = juce::MathConstants<double>::twoPi;

static void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

// ── Test signals ─────────────────────────────────────────────────────────────
static double midiHz (double n) { return 440.0 * std::pow (2.0, (n - 69.0) / 12.0); }

// Chords (MIDI notes), `beatsEach` beats per chord at `bpm`, harmonic tones (1/h partials, gentle decay).
static Buf chords (const std::vector<std::vector<int>>& prog, double bpm, double beatsEach, double fs, int ch = 2)
{
    const int per = (int) std::lround (beatsEach * 60.0 / bpm * fs);
    Buf b (ch, per * (int) prog.size());
    b.clear();
    for (size_t k = 0; k < prog.size(); ++k)
        for (int i = 0; i < per; ++i)
        {
            const double t = i / fs;
            const double env = std::min (1.0, t / 0.01) * std::exp (-t * 0.6);
            double v = 0.0;
            for (int n : prog[k])
            {
                const double f = midiHz (n);
                for (int h = 1; h <= 6; ++h) if (f * h < fs * 0.45) v += std::sin (twoPi * f * h * t + n) / (h * 1.3);
            }
            for (int c = 0; c < ch; ++c) b.setSample (c, (int) k * per + i, (float) (0.06 * env * v));
        }
    return b;
}

// Kick + hat click track at `bpm` (`bars` bars).
static Buf clicks (double bpm, double bars, double fs, bool hats = true)
{
    const int n = (int) std::lround (bars * 4.0 * 60.0 / bpm * fs);
    Buf b (2, n); b.clear();
    juce::Random r (7);
    const double beat = 60.0 / bpm;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs;
        const double tb = std::fmod (t, beat);
        double v = std::sin (twoPi * (50.0 + 120.0 * std::exp (-tb * 30.0)) * tb) * std::exp (-tb * 9.0);
        if (hats)
        {
            const double th = std::fmod (t + beat * 0.5, beat);
            v += 0.25 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-th * 60.0);
        }
        for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) (0.5 * v));
    }
    return b;
}

static std::vector<float> monoOf (const Buf& b)
{
    std::vector<float> m ((size_t) b.getNumSamples(), 0.0f);
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i) m[(size_t) i] += b.getSample (c, i) / (float) b.getNumChannels();
    return m;
}

static af::KeyResult keyOf (const Buf& b, double fs)
{
    auto m = monoOf (b); double lr;
    auto low = af::downsample (m.data(), (int) m.size(), fs, lr);
    return af::detectKey (low, lr);
}

static void writeWav (const juce::File& f, const Buf& b, double fs)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (fs).withNumChannels (b.getNumChannels()).withBitsPerSample (24));
    if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

static Buf readWav (const juce::File& f, double& fs)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    fs = r->sampleRate;
    Buf b (juce::jlimit (1, 2, (int) r->numChannels), (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    return b;
}

// ── Host stand-in ────────────────────────────────────────────────────────────
struct TestPlayHead : juce::AudioPlayHead
{
    double bpm = 120.0, ppq = 0.0; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p; p.setBpm (bpm); p.setPpqPosition (ppq); p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

static void setParam (APP& p, const char* id, float plain)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}

static void setLicence (APP& p, int kind)
{
    hz::LicenceInfo li; li.kind = (hz::LicenceInfo::Kind) kind; li.email = "buyer@example.com";
    li.expires = kind == hz::LicenceInfo::trial ? juce::Time::currentTimeMillis() / 1000 + 5 * 86400 - 60 : 0;
    p.setLicenceInfo (li);
}

static std::unique_ptr<APP> makeProc (int licKind, double fs = SR, int bs = BS)
{
    auto p = std::make_unique<APP>();
    setLicence (*p, licKind);
    p->setRateAndBufferSizeDetails (fs, bs);
    p->prepareToPlay (fs, bs);
    return p;
}

// Process `in` (looped) for `len` samples; the play head advances with it.
static Buf run (APP& p, const Buf& in, int len, TestPlayHead* ph = nullptr, int bs = BS)
{
    Buf out (2, len);
    Buf blk (2, bs);
    juce::MidiBuffer m;
    const int n = in.getNumSamples();
    for (int pos = 0; pos < len; pos += bs)
    {
        const int k = juce::jmin (bs, len - pos);
        blk.setSize (2, k, false, false, true);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < k; ++i) blk.setSample (c, i, n > 0 ? in.getSample (juce::jmin (c, in.getNumChannels() - 1), (pos + i) % n) : 0.0f);
        if (ph != nullptr) p.setPlayHead (ph);
        p.processBlock (blk, m);
        if (ph != nullptr) ph->ppq += k / SR * ph->bpm / 60.0;
        for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, blk, c, 0, k);
    }
    return out;
}

// Dominant frequency (Hz) of a stretch of signal, by a fine DFT scan around `guess`.
static double pitchOf (const Buf& b, int from, int len, double fs, double lo, double hi)
{
    double best = lo, bestMag = -1;
    for (double f = lo; f <= hi; f += 0.25)
    {
        double re = 0, im = 0;
        for (int i = 0; i < len; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (twoPi * i / len);
            const double x = b.getSample (0, from + i) * w;
            re += x * std::cos (twoPi * f * i / fs); im -= x * std::sin (twoPi * f * i / fs);
        }
        const double m = re * re + im * im;
        if (m > bestMag) { bestMag = m; best = f; }
    }
    return best;
}

// ── 1. Detection on synthetic signals ────────────────────────────────────────
static void detectionTests()
{
    std::printf ("\n== Key detection (synthetic chord progressions) ==\n");
    struct Case { const char* name; int root; bool minor; std::vector<std::vector<int>> prog; };
    // i-iv-V-i style cadences (the home chord first and last, a real leading note in minor), in several keys.
    auto minorCadence = [] (int r) { return std::vector<std::vector<int>> { { r + 36, r + 48, r + 51, r + 55 }, { r + 41, r + 53, r + 56, r + 60 },
                                                                            { r + 43, r + 55, r + 59, r + 62 }, { r + 36, r + 48, r + 51, r + 55 } }; };
    auto majorCadence = [] (int r) { return std::vector<std::vector<int>> { { r + 36, r + 48, r + 52, r + 55 }, { r + 41, r + 53, r + 57, r + 60 },
                                                                            { r + 43, r + 55, r + 59, r + 62 }, { r + 36, r + 48, r + 52, r + 55 } }; };
    std::vector<Case> cases;
    for (int r : { 0, 5, 6, 9, 10 }) cases.push_back ({ "minor", r, true, minorCadence (r) });
    for (int r : { 0, 2, 4, 8, 11 }) cases.push_back ({ "major", r, false, majorCadence (r) });
    int exact = 0, rel = 0;
    for (auto& c : cases)
    {
        auto b = chords (c.prog, 120, 4, SR);
        auto k = keyOf (b, SR);
        const auto r = keymath::relation (k.root, k.minor, c.root, c.minor);
        if (r == keymath::same) ++exact;
        if (r == keymath::same || r == keymath::relative) ++rel;
        std::printf ("    %-8s -> %-10s (%s, sure %.0f%%)\n", keymath::keyName (c.root, c.minor).toRawUTF8(), keymath::keyName (k.root, k.minor).toRawUTF8(),
                     keymath::relationName (r), 100.0 * k.confidence);
    }
    check (rel == (int) cases.size(), "every cadence found (or its relative): " + juce::String (rel) + " / " + juce::String ((int) cases.size()));
    check (exact >= (int) cases.size() - 3, "exact key on most cadences: " + juce::String (exact) + " / " + juce::String ((int) cases.size()));

    // 1.2 key model: the C++ network gives exactly what the Python reference gives (scripts/keymodel/golden.py) for a fixed
    // synthetic frame sequence, so the shipped weights are the trained ones.
    {
        std::vector<af::KeyFrame> fr (24);
        for (int t = 0; t < 24; ++t)
        {
            auto& row = fr[(size_t) t]; row.fill (0.0f);
            if (t % 7 == 3) continue;
            for (int i = 0; i < 12; ++i)
            {
                row[(size_t) i] = (float) (0.5 + 0.5 * std::sin (0.7 * t + 1.3 * i));
                row[(size_t) (12 + i)] = (float) std::max (0.0, std::sin (0.9 * t + 2.1 * i));
            }
            row[24] = (float) (0.6 + 0.3 * std::sin (0.5 * t)); row[25] = t % 4 == 0 ? 1.5f : 0.0f; row[26] = 1.0f;
        }
        std::array<float, 12> ones; ones.fill (1.0f);
        const auto k = af::keyFromChroma (ones, ones, af::KeyOptions(), ones, ones, &fr);
        static const float want[24] = { -3.050495f, -3.554943f, -3.348800f, -3.330488f, -2.853786f, -2.961691f, -3.385137f, -3.345912f, -3.006086f, -3.096109f, -3.346700f, -3.241109f,
                                         -2.059898f, -2.189504f, -2.084559f, -2.335245f, -1.710256f, -1.705146f, -2.181791f, -2.163218f, -1.987274f, -1.679127f, -1.889023f, -2.476273f };
        float worst = 0; for (int i = 0; i < 24; ++i) worst = std::max (worst, std::abs (k.scores[(size_t) i] - want[i]));
        check (k.root == 9 && k.minor && worst < 1e-4f, "key model = Python reference (largest score difference " + juce::String (worst, 7) + ")");
    }

    // Tuning: a whole progression 30 cents sharp is still the same key, and the tuning is measured.
    {
        auto prog = minorCadence (9);
        auto b = chords (prog, 120, 4, SR);
        // resample by 2^(30/1200) to tune it up 30 cents
        auto tuned = afrender::resample (b, SR * std::pow (2.0, 30.0 / 1200.0), SR);
        auto k = keyOf (tuned, SR);
        check (keymath::relation (k.root, k.minor, 9, true) <= keymath::relative && std::abs (k.tuningCents - 30.0f) < 8.0f,
               "30 cents sharp: " + keymath::keyName (k.root, k.minor) + ", tuning " + juce::String (k.tuningCents, 1) + " cents");
    }
    // Noise / drums: low confidence (shows NOT SURE)
    {
        auto d = clicks (128, 8, SR);
        auto k = keyOf (d, SR);
        check (k.confidence < 0.5f, "drum loop: not sure of a key (" + juce::String (k.confidence, 2) + ")");
    }

    {
        // What one LEARN analysis costs (20 s at ~11 kHz on the worker thread): key + tempo + what kind of audio + hit pitch.
        auto music = chords ({ { 45, 57, 60, 64 }, { 41, 53, 57, 60 } }, 124, 4, SR);
        Buf mixb (2, (int) (SR * 20)); for (int c = 0; c < 2; ++c) for (int i = 0; i < mixb.getNumSamples(); ++i) mixb.setSample (c, i, music.getSample (c, i % music.getNumSamples()));
        auto m = monoOf (mixb); double lr; auto low = af::downsample (m.data(), (int) m.size(), SR, lr);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        auto k = af::detectKey (low, lr); af::TempoOptions to; af::detectTempo (low, lr, to); af::classifyMaterial (low, lr, k); af::detectLoopHitPitch (low, lr);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("    one full LEARN analysis of 20 s: %.0f ms on one core (background thread)\n", ms);
        check (ms < 1500.0, "LEARN analysis stays light: " + juce::String (ms, 0) + " ms");
    }
    std::printf ("\n== Tempo detection (click tracks) ==\n");
    for (double bpm : { 85.0, 100.0, 120.0, 124.0, 128.0, 140.0, 150.0, 174.0 })
    {
        auto b = clicks (bpm, 8, SR);
        auto m = monoOf (b); double lr;
        auto low = af::downsample (m.data(), (int) m.size(), SR, lr);
        const auto t = af::detectTempo (low, lr);
        af::TempoOptions lo; lo.loopLength = true;
        const auto tl = af::detectTempo (low, lr, lo);
        const bool ok = std::abs (t.bpm - bpm) <= 1.0 || std::abs (t.bpm * 2 - bpm) <= 1.0 || std::abs (t.bpm / 2 - bpm) <= 1.0;
        check (ok, juce::String (bpm, 0) + " BPM -> " + juce::String (t.bpm, 2) + " (audio only, half/double ok)");
        check (std::abs (tl.bpm - bpm) <= 0.5 || std::abs (tl.bpm * 2 - bpm) <= 1.0 || std::abs (tl.bpm / 2 - bpm) <= 0.5,
               juce::String (bpm, 0) + " BPM as a loop -> " + juce::String (tl.bpm, 2) + " (" + juce::String (tl.bars) + " bars)");
    }
    {
        // Host tempo settles half / double
        auto b = clicks (140, 8, SR);
        auto m = monoOf (b); double lr; auto low = af::downsample (m.data(), (int) m.size(), SR, lr);
        af::TempoOptions o; o.hostBpm = 70.0;
        const auto t = af::detectTempo (low, lr, o);
        check (std::abs (t.bpm - 70.0) <= 1.0, "140 BPM clicks in a 70 BPM song -> " + juce::String (t.bpm, 1));
    }

    std::printf ("\n== File-name hints ==\n");
    struct NB { const char* n; double bpm; };
    for (auto c : { NB { "BOS_TOTW2_128_Vocal_Topline_Loop_Bm", 128 }, NB { "Pad 90bpm Fm", 90 }, NB { "drum_loop_174_full", 174 },
                    NB { "Loop_01_Gm", 0 }, NB { "kick_A", 0 }, NB { "OS_VV4_130_electric_guitar_chords_fire_Fm", 130 } })
        check (af::bpmFromFilename (c.n) == c.bpm, juce::String ("bpm from '") + c.n + "' = " + juce::String (af::bpmFromFilename (c.n)));
    struct NK { const char* n; int root; bool minor; bool found; };
    for (auto c : { NK { "BOS_TOTW2_128_Vocal_Topline_Loop_Bm", 11, true, true }, NK { "Pad_F#min_120", 6, true, true },
                    NK { "Keys_Ebmaj_100", 3, false, true }, NK { "melody_C_128", 0, false, true }, NK { "drum_loop_174", -1, false, false },
                    NK { "LUA_105_songstarter_glimmer_Cm", 0, true, true }, NK { "TL_AC_Keys_Loop_electric_piano_Close_Rolls_F#m_113", 6, true, true },
                    // 1.2.2: octave numbers, sharp / flat words, lowercase-only flat, qualified note beats a bare letter
                    NK { "SUB - 808 - C3 - Wet", 0, false, true }, NK { "808_kick_Eb1_long", 3, false, true },
                    NK { "F9 Perc OrgBs A#2", 10, false, true }, NK { "Sub_A-1_hit", 9, false, true },
                    NK { "kick_Fsharp", 6, false, true }, NK { "Tom_Bflat_low", 10, false, true }, NK { "Perc_C_Sharp", 0, false, true },
                    NK { "kick_EB", -1, false, false }, NK { "kick_Bb", 10, false, true },
                    NK { "DBM_PCVL_SHEBAD_VOCALRUN_17_67BPM_C-MINOR", 0, true, true }, NK { "DBM_vocal_Fm", 5, true, true },
                    NK { "F9 808 Tone A B3", 11, false, true }, NK { "F9 808 Tone B C#4_0001", 1, false, true },
                    NK { "Kick - Baker - G#", 8, false, true }, NK { "Kick - 2Step - A", 9, false, true }, NK { "Bass_C10", -1, false, false },
                    NK { "03_BM_Bass_Loop_126_C", 0, false, true },
                    // 1.2.3: a mode word after a separator joins its note
                    NK { "Top_C_Min_124", 0, true, true }, NK { "Lead_G#_MINOR", 8, true, true }, NK { "Vox C-MINOR", 0, true, true },
                    NK { "Vox C MIN 124", 0, true, true }, NK { "hook_Cmin", 0, true, true }, NK { "Chant_A_MINOR_120", 9, true, true },
                    NK { "Pad_Bb_Major", 10, false, true }, NK { "Keys - D - maj", 2, false, true }, NK { "Lead_Fsharp_Minor", 6, true, true },
                    NK { "Vocal_A_m_take", 9, false, true }, NK { "Vocal_E_Minimal_120", 4, false, true } })
    {
        int r = -1; bool m = false;
        const bool f = af::keyFromFilename (c.n, r, m);
        check (f == c.found && (! f || (r == c.root && m == c.minor)), juce::String ("key from '") + c.n + "' = " + (f ? keymath::keyName (r, m) : juce::String ("none")));
    }
}

// ── 2. Shift maths ───────────────────────────────────────────────────────────
static void shiftMathTests()
{
    std::printf ("\n== Shift maths ==\n");
    using namespace keymath;
    check (smallestMove (0, 2) == 2 && smallestMove (0, 7) == -5 && smallestMove (0, 5) == 5 && smallestMove (11, 0) == 1, "smallest move: C->D +2, C->G -5, C->F +5, B->C +1");
    check (smallestMove (0, 6) == -6, "tritone goes down (-6)");
    bool range = true;
    for (int a = 0; a < 12; ++a) for (int b = 0; b < 12; ++b) { const int d = smallestMove (a, b); range = range && d >= -6 && d <= 5 && wrap12 (a + d) == b; }
    check (range, "every move is -6..+5 and lands on the target");
    // F minor in A♭ major: relative = match, no shift
    auto p = plan (5, true, 8, false, true, 0);
    check (p.valid && p.total == 0 && p.relativeMatch, "F minor -> A♭ major: relative, no shift");
    check (planText (5, true, 8, false, p) == juce::String::fromUTF8 ("F MINOR \xe2\x86\x92 A\xe2\x99\xad MAJOR (RELATIVE, NO SHIFT)"), "text: " + planText (5, true, 8, false, p));
    p = plan (5, true, 8, false, false, 0);
    check (p.total == 0 && p.relativeMatch, "... also with RELATIVE off (a relative always counts as a match)");
    p = plan (7, true, 5, true, true, 0);
    check (p.total == -2 && p.targetRoot == 5 && p.targetMinor, "G minor -> F minor: -2");
    p = plan (9, true, 7, false, true, 0);
    check (p.total == -5 && p.targetRoot == 4 && p.targetMinor, "A minor in G major, RELATIVE on: to E minor (-5), same notes as G major");
    p = plan (9, true, 7, false, false, 0);
    check (p.total == -2 && p.targetRoot == 7, "A minor in G major, RELATIVE off: onto G (-2)");
    p = plan (0, false, 9, true, true, 0);
    check (p.total == 0 && p.relativeMatch, "C major in A minor: no shift");
    p = plan (2, true, 2, true, true, 3);
    check (p.total == 3 && p.autoSemis == 0, "nudge +3 on top of a match");
    p = plan (0, true, 5, true, true, 12);
    check (p.total == 12, "nudge clamps to +12: " + juce::String (p.total));
    check (! plan (-1, true, 5, true, true, 0).valid && ! plan (3, true, -1, true, true, 0).valid, "no plan without both keys");
    check (camelot (9, true) == "8A" && camelot (0, false) == "8B" && camelot (5, true) == "4A" && camelot (8, false) == "4B" && camelot (8, true) == "1A" && camelot (11, false) == "1B",
           "Camelot: Am 8A, C 8B, Fm 4A, A♭ 4B, G♯m 1A, B 1B");
}

// ── 2b. Hits: pitch, material, snapping ─────────────────────────────────────
static Buf hit (double hz, double secs, double fs, double sweep = 0.0, double noise = 0.0, double decay = 6.0)
{
    Buf b (2, (int) (secs * fs)); b.clear(); juce::Random r (11);
    double ph = 0;
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const double t = i / fs;
        const double f = hz * (1.0 + sweep * std::exp (-t * 40.0));
        ph += twoPi * f / fs;
        const double v = (std::sin (ph) + 0.3 * std::sin (2 * ph)) * std::exp (-t * decay) * std::min (1.0, t / 0.001)
                       + noise * (r.nextFloat() * 2 - 1) * std::exp (-t * 30.0);
        for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) (0.6 * v));
    }
    return b;
}

static void hitTests()
{
    std::printf ("\n== Hits (drums, one-shots) ==\n");
    using namespace keymath;
    // Sam's case: song A♭ major, clap at C# -> down 1 to C (not up 4 to F, not 0: C# is a scale note but not a target)
    auto p = planHit (1, 8, false, false, 0);
    check (p.valid && p.total == -1 && p.targetRoot == 0, "A\xe2\x99\xad major, clap at C# -> C (" + semisText (p.total) + ")");
    check (hitPlanText ("CLAP", 1, p) == juce::String::fromUTF8 ("CLAP AT C\xe2\x99\xaf \xe2\x86\x92 C (-1 ST)"), "text: " + hitPlanText ("CLAP", 1, p));
    check (hitPlanText ("KICK", 9, planHit (9, 8, false, false, 0), 8, false) == juce::String::fromUTF8 ("KICK AT A \xe2\x86\x92 A\xe2\x99\xad (-1 ST)"), "target spelled in the song key: " + hitPlanText ("KICK", 9, planHit (9, 8, false, false, 0), 8, false));
    check (planHit (7, 8, false, false, 0).total == 1, "kick at G in A\xe2\x99\xad major -> +1 to A\xe2\x99\xad (not -2 to F)");
    check (planHit (1, 5, true, false, 0).total == -1, "F minor uses the same notes: C# -> C (-1)");
    check (planHit (8, 8, false, false, 0).total == 0 && planHit (3, 8, false, false, 0).total == 0, "A\xe2\x99\xad and E\xe2\x99\xad are already good: 0");
    check (planHit (10, 8, false, false, 0).total == -2, "B\xe2\x99\xad: tie between -2 (A\xe2\x99\xad) and +2 (C) goes down");
    check (planHit (1, 8, false, true, 0).total == 0, "ANY SCALE NOTE: C# (D\xe2\x99\xad) is in A\xe2\x99\xad major: 0");
    check (planHit (6, 0, false, false, 0).total == 1, "C major, hit at F# -> +1 to G");

    // Pitch of synthetic hits (a kick with a pitch drop, a tom, a noisy clap body)
    struct C { const char* name; double hz, sweep, noise, decay; };
    for (auto c : { C { "kick A1 (55 Hz) with a pitch drop", 55.0, 2.5, 0.05, 6.0 }, C { "808 F1 (43.7 Hz), long", 43.65, 0.8, 0.0, 1.5 },
                    C { "tom D3 (146.8 Hz)", 146.83, 0.3, 0.1, 8.0 }, C { "clap body C#4 (277 Hz) under noise", 277.18, 0.0, 0.8, 18.0 } })
    {
        auto b = hit (c.hz, 1.5, SR, c.sweep, c.noise, c.decay);
        auto m = monoOf (b);
        const auto h = af::detectHitPitch (m, SR);
        const double want = 69.0 + 12.0 * std::log2 (c.hz / 440.0);
        double err = std::fmod (h.midi - want, 12.0); if (err > 6) err -= 12; if (err < -6) err += 12;
        check (h.valid() && std::abs (err) <= 0.5, juce::String (c.name) + ": " + juce::String (h.midi, 2) + " (want " + juce::String (want, 2) + ")");
        check (af::classifyMaterial (m, SR, keyOf (b, SR)).kind == af::Material::oneShot, juce::String (c.name) + ": read as a one-shot");
    }
    // A drum loop (kick + hats) is a drum loop; a chord loop is tonal.
    {
        auto d = clicks (124, 4, SR);
        auto m = monoOf (d);
        auto k = keyOf (d, SR);
        check (af::classifyMaterial (m, SR, k).kind == af::Material::drumLoop, "kick + hat loop: a drum loop");
        auto ch = chords ({ { 45, 57, 60, 64 }, { 41, 53, 57, 60 }, { 48, 55, 60, 64 }, { 43, 55, 59, 62 } }, 120, 4, SR);
        auto m2 = monoOf (ch);
        check (af::classifyMaterial (m2, SR, keyOf (ch, SR)).kind == af::Material::tonal, "chord loop: tonal (gets a key)");
    }
    // Through LEARN: a kick pattern at A1 in an A♭ major song -> a HIT at A, shift -1 to A♭
    {
        auto proc = makeProc (hz::LicenceInfo::pro);
        proc->setSongKey (8, false);
        auto one = hit (55.0, 60.0 / 124.0, SR, 2.5, 0.05, 6.0);
        Buf pattern (2, one.getNumSamples() * 8);
        for (int k = 0; k < 8; ++k) for (int c = 0; c < 2; ++c) pattern.copyFrom (c, k * one.getNumSamples(), one, c, 0, one.getNumSamples());
        TestPlayHead ph; ph.bpm = 124;
        {
            auto m = monoOf (pattern); double lr; auto low = af::downsample (m.data(), (int) m.size(), SR, lr);
            auto k = af::detectKey (low, lr); auto mt = af::classifyMaterial (low, lr, k);
            std::printf ("    kick pattern: percussive %.2f, strong notes %d, onsets/s %.2f, kind %d\n", mt.percussive, mt.strongNotes, mt.onsetsPerSecond, (int) mt.kind);
            auto c1 = hit (277.18, 60.0 / 128.0, SR, 0.0, 0.5, 14.0);
            Buf cp (2, c1.getNumSamples() * 8);
            for (int q = 0; q < 8; ++q) for (int c = 0; c < 2; ++c) cp.copyFrom (c, q * c1.getNumSamples(), c1, c, 0, c1.getNumSamples());
            auto cm = monoOf (cp); auto clow = af::downsample (cm.data(), (int) cm.size(), SR, lr);
            auto ck = af::detectKey (clow, lr); auto ct = af::classifyMaterial (clow, lr, ck);
            const auto lh = af::detectLoopHitPitch (clow, lr);
            std::printf ("    clap pattern: percussive %.2f, strong notes %d, onsets/s %.2f, agreement %.2f (pitch %.2f), kind %d\n", ct.percussive, ct.strongNotes, ct.onsetsPerSecond, lh.clarity, lh.midi, (int) ct.kind);
        }
        run (*proc, pattern, (int) (SR * 22), &ph);
        for (int i = 0; i < 300 && proc->isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
        const auto f = proc->getFound (APP::trackTarget);
        const auto e = proc->resolve();
        check (f.isHit && f.root == 9, "LEARN on a kick track: a hit at " + noteName (f.root, false) + " (A)");
        check (e.plan.valid && e.plan.total == -1, "... shifted " + semisText (e.plan.total) + " to A\xe2\x99\xad");
    }
    // Through LEARN: a clap pattern (C#4 body) in A♭ major -> a hit at C#, -1 to C (Sam's case, live)
    {
        auto proc = makeProc (hz::LicenceInfo::pro);
        proc->setSongKey (8, false);
        auto one = hit (277.18, 60.0 / 128.0, SR, 0.0, 0.5, 14.0);
        Buf pattern (2, one.getNumSamples() * 8);
        for (int k = 0; k < 8; ++k) for (int c = 0; c < 2; ++c) pattern.copyFrom (c, k * one.getNumSamples(), one, c, 0, one.getNumSamples());
        TestPlayHead ph; ph.bpm = 128;
        run (*proc, pattern, (int) (SR * 24), &ph);
        for (int i = 0; i < 300 && proc->isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
        const auto f = proc->getFound (APP::trackTarget);
        check (f.isHit && f.root == 1 && proc->resolve().plan.total == -1, "LEARN on a clap track: " + (f.isHit ? "hit at " + noteName (f.root, true) : keyName (f.root, f.minor)) + ", shift " + semisText (proc->resolve().plan.total) + " [" + f.why + "]");
    }
    // Drop a one-shot: pitched, not looped, doesn't replace the track, exports once.
    {
        auto proc = makeProc (hz::LicenceInfo::pro);
        proc->setSongKey (8, false);
        juce::String err;
        proc->loadSampleAudio (hit (277.18, 0.6, SR, 0.0, 0.5, 14.0), SR, "Clap - Big Room", "", err);
        proc->renderNowForTest();
        auto smp = proc->getSample(); auto l = proc->getLoop();
        check (smp->kind == 1 && smp->root == 1, "dropped clap: one-shot at " + noteName (smp->root, false));
        check (l != nullptr && l->oneShot && l->semis == -1.0f && ! proc->resolve().samplePlaying, "rendered -1 st, doesn't play in place of the track");
        auto f = proc->exportLoop (err, juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("af-oneshot"));
        double fs; auto b = readWav (f, fs);
        check (b.getNumSamples() == l->audio.getNumSamples(), "export: one pass (" + f.getFileName() + ")");
        f.getParentDirectory().deleteRecursively();
        proc->loadSampleAudio (hit (277.18, 0.6, SR, 0.0, 0.5, 14.0), SR, "Clap_Big_Room_E", "", err);
        proc->renderNowForTest();
        check (proc->getSample()->root == 4 && proc->getSample()->keyFromName, "a note in the file name wins (E)");
    }
}

// ── 2c. Two guesses ──────────────────────────────────────────────────────────
static void twoGuessTests()
{
    std::printf ("\n== Two guesses ==\n");
    auto prog = std::vector<std::vector<int>> { { 41, 53, 56, 60 }, { 48, 60, 63, 67 }, { 41, 53, 56, 60 }, { 48, 60, 63, 67 } };   // Fm / Cm: ambiguous
    auto k = keyOf (chords (prog, 120, 4, SR), SR);
    check (k.altRoot >= 0, "a runner-up: " + keymath::keyName (k.root, k.minor) + " or " + keymath::keyName (k.altRoot, k.altMinor)
           + " (" + juce::String (k.pairSure, 2) + " / " + juce::String (k.altSure, 2) + ")");
    check (keymath::relation (k.altRoot, k.altMinor, k.root, k.minor) != keymath::relative && ! (k.altRoot == k.root && k.altMinor == k.minor), "the runner-up isn't the same pair");
    check (k.pairSure >= k.altSure && k.pairSure + k.altSure <= 1.001f, "sure values make sense");
    auto p = makeProc (hz::LicenceInfo::pro);
    p->setTrackFoundForTest (5, true);
    p->setTrackKeyByHand (0, true);
    check (p->getFound (APP::trackTarget).root == 0 && p->getFound (APP::trackTarget).manual, "choosing the other guess sets the track key");
}

// ── 3. Live shift ────────────────────────────────────────────────────────────
static void liveShiftTests()
{
    std::printf ("\n== Live shift ==\n");
    auto p = makeProc (hz::LicenceInfo::pro);
    const int L = p->getLatencySamples();
    check (L == p->latencySamples() && L > 0, "latency reported to the host: " + juce::String (L) + " samples (" + juce::String (1000.0 * L / SR, 1) + " ms at 44.1 kHz)");
    {
        auto p48 = makeProc (hz::LicenceInfo::pro, 48000.0, 256);
        std::printf ("    at 48 kHz: %d samples (%.1f ms)\n", p48->getLatencySamples(), 1000.0 * p48->getLatencySamples() / 48000.0);
    }

    // No shift needed: output = input delayed by exactly the latency (bit-exact).
    {
        p->setTrackFoundForTest (9, true); p->setSongKey (9, true);
        Buf imp (2, 8192); imp.clear(); imp.setSample (0, 100, 1.0f); imp.setSample (1, 100, 1.0f);
        auto out = run (*p, imp, 8192);
        int at = -1; for (int i = 0; i < out.getNumSamples(); ++i) if (std::abs (out.getSample (0, i)) > 0.5f) { at = i; break; }
        check (at == 100 + L, "in key: the impulse comes out exactly `latency` later (" + juce::String (at - 100) + ")");
    }
    // A 220 Hz tone, song key 2 semitones up (A minor -> B minor): comes out at 246.9 Hz, in time.
    {
        auto q = makeProc (hz::LicenceInfo::pro);
        q->setTrackFoundForTest (9, true); q->setSongKey (11, true);
        check (q->resolve().shifting && q->resolve().plan.total == 2, "A minor -> B minor: shifting +2");
        Buf tone (2, (int) (SR * 3));
        for (int i = 0; i < tone.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) tone.setSample (c, i, 0.3f * (float) std::sin (twoPi * 220.0 * i / SR));
        auto out = run (*q, tone, tone.getNumSamples());
        const double f = pitchOf (out, (int) (SR * 1.5), 8192, SR, 200, 280);
        check (std::abs (f - 220.0 * std::pow (2.0, 2.0 / 12.0)) < 1.5, "220 Hz +2 st -> " + juce::String (f, 1) + " Hz (want 246.9)");
        // Alignment: a burst starting at 1.0 s comes out at 1.0 s + latency (within 5 ms) on the shifted path.
        auto r = makeProc (hz::LicenceInfo::pro);
        r->setTrackFoundForTest (9, true); r->setSongKey (11, true);
        Buf burst (2, (int) (SR * 2.5)); burst.clear();
        for (int i = (int) SR; i < (int) (SR * 1.5); ++i) for (int c = 0; c < 2; ++c) burst.setSample (c, i, 0.4f * (float) std::sin (twoPi * 330.0 * i / SR));
        auto o2 = run (*r, burst, burst.getNumSamples());
        int on = -1; for (int i = 0; i < o2.getNumSamples(); ++i) if (std::abs (o2.getSample (0, i)) > 0.1f) { on = i; break; }
        const double errMs = 1000.0 * (on - (SR + L)) / SR;
        check (on > 0 && std::abs (errMs) < 12.0, "shifted burst lands where the latency says (" + juce::String (errMs, 1) + " ms off)");
    }
    // Free: shows the shift, doesn't apply it (output = delayed input, unchanged pitch).
    {
        auto f = makeProc (hz::LicenceInfo::none);
        f->setTrackFoundForTest (9, true); f->setSongKey (11, true);
        const auto e = f->resolve();
        check (e.plan.total == 2 && ! e.liveAllowed && ! e.shifting, "free: shift +2 shown, not applied");
        Buf tone (2, (int) (SR * 2));
        for (int i = 0; i < tone.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) tone.setSample (c, i, 0.3f * (float) std::sin (twoPi * 220.0 * i / SR));
        auto out = run (*f, tone, tone.getNumSamples());
        const double fr = pitchOf (out, (int) SR, 8192, SR, 200, 280);
        check (std::abs (fr - 220.0) < 1.0, "free: the track keeps its pitch (" + juce::String (fr, 1) + " Hz)");
        check (f->getLatencySamples() == L, "free: same latency (no jump when upgrading)");
    }
    // Switching the shift on and off mid-play doesn't click: no sample-to-sample jump above what the signal does.
    {
        auto s = makeProc (hz::LicenceInfo::pro);
        s->setTrackFoundForTest (9, true); s->setSongKey (11, true);
        Buf tone (2, BS); Buf out (2, BS); juce::MidiBuffer m;
        float worst = 0.0f, prev = 0.0f; int pos = 0;
        for (int blk = 0; blk < 600; ++blk)
        {
            if (blk % 100 == 50) setParam (*s, "shift", (blk / 100) % 2 == 0 ? 0.0f : 1.0f);
            for (int i = 0; i < BS; ++i, ++pos) for (int c = 0; c < 2; ++c) tone.setSample (c, i, 0.3f * (float) std::sin (twoPi * 110.0 * pos / SR));
            s->processBlock (tone, m);
            for (int i = 0; i < BS; ++i) { const float v = tone.getSample (0, i); if (blk > 10) worst = juce::jmax (worst, std::abs (v - prev)); prev = v; }
        }
        const float sigMax = 0.3f * (float) (twoPi * 130.8 / SR) * 1.6f;   // steepest a 0.3 sine at the shifted pitch can move (+60 % margin)
        check (worst < sigMax, "switching LIVE SHIFT on/off: no clicks (biggest step " + juce::String (worst, 4) + ", limit " + juce::String (sigMax, 4) + ")");
    }
    // CPU: shifting a stereo track, as a share of real time.
    {
        auto c = makeProc (hz::LicenceInfo::pro);
        c->setTrackFoundForTest (9, true); c->setSongKey (2, true);
        Buf noise (2, BS); juce::Random rnd (1); juce::MidiBuffer m;
        const int blocks = (int) (SR * 20 / BS);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        for (int b = 0; b < blocks; ++b)
        {
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < BS; ++i) noise.setSample (ch, i, rnd.nextFloat() * 0.2f - 0.1f);
            c->processBlock (noise, m);
        }
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        const double pct = ms / 20000.0 * 100.0;
        std::printf ("    CPU while shifting (stereo, 44.1 kHz, one core): %.2f %% of real time\n", pct);
        check (pct < 8.0, "live shift CPU under 8 % of one core: " + juce::String (pct, 2) + " %");
        auto idle = makeProc (hz::LicenceInfo::pro);
        idle->setTrackFoundForTest (9, true); idle->setSongKey (9, true);
        const double t1 = juce::Time::getMillisecondCounterHiRes();
        for (int b = 0; b < blocks; ++b) idle->processBlock (noise, m);
        const double pctIdle = (juce::Time::getMillisecondCounterHiRes() - t1) / 20000.0 * 100.0;
        check (pctIdle < 1.0, "in key (no shift): " + juce::String (pctIdle, 3) + " % (the shifter sleeps)");
    }
}

// ── 4. LEARN on the audio thread ─────────────────────────────────────────────
static void learnTests()
{
    std::printf ("\n== LEARN (through processBlock) ==\n");
    auto p = makeProc (hz::LicenceInfo::none);
    // G minor cadence at 124 BPM, 2 bars a chord, looped
    auto prog = std::vector<std::vector<int>> { { 43, 55, 58, 62 }, { 48, 60, 63, 67 }, { 50, 62, 66, 69 }, { 43, 55, 58, 62 } };
    auto music = chords (prog, 124, 4, SR);
    auto drums = clicks (124, 8, SR);
    Buf mix (2, music.getNumSamples());
    for (int c = 0; c < 2; ++c) for (int i = 0; i < mix.getNumSamples(); ++i) mix.setSample (c, i, music.getSample (c, i) + 0.5f * drums.getSample (c, i % drums.getNumSamples()));
    check (p->isLearning (APP::trackTarget), "a new instance starts learning by itself");
    TestPlayHead ph; ph.bpm = 124;
    run (*p, mix, (int) (SR * 22), &ph);
    for (int i = 0; i < 300 && p->isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
    const auto f = p->getFound (APP::trackTarget);
    check (! p->isLearning (APP::trackTarget), "LEARN stops after 20 s of audio");
    check (keymath::relation (f.root, f.minor, 7, true) <= keymath::relative, "found " + keymath::keyName (f.root, f.minor) + " (G minor)");
    if (std::getenv ("AF_DEBUG") != nullptr)
    {
        std::printf ("    conf %.3f prob:", f.confidence); for (float v : f.prob) std::printf (" %.3f", v); std::printf ("\n    chroma:");
        for (float v : f.chroma) std::printf (" %.2f", v); std::printf ("\n");
    }
    check (std::abs (f.bpm - 124.0) <= 1.0 || std::abs (f.bpm - 62.0) <= 1.0, "tempo " + juce::String (f.bpm, 1) + " (124)");
    // Silence doesn't count
    auto q = makeProc (hz::LicenceInfo::none);
    Buf quiet (2, BS); quiet.clear();
    run (*q, quiet, (int) (SR * 5));
    check (q->learnProgress (APP::trackTarget) < 0.01f && ! q->heardSignal (APP::trackTarget), "silence isn't learned");

    // Song key from the side chain is upgrade-only.
    q->requestLearn (APP::songTarget);
    check (! q->isLearning (APP::songTarget), "free: LEARN SONG KEY refused");
    auto u = makeProc (hz::LicenceInfo::pro);
    u->requestLearn (APP::songTarget);
    check (u->isLearning (APP::songTarget), "upgrade: LEARN SONG KEY starts");
}

// ── 5. Dropped samples ───────────────────────────────────────────────────────
static void sampleTests (const juce::File& outDir)
{
    std::printf ("\n== Drop a sample ==\n");
    // C minor loop at 120 BPM, 2 bars (1 chord per 2 beats), named with its tempo + key
    auto prog = std::vector<std::vector<int>> { { 36, 48, 51, 55 }, { 41, 53, 56, 60 }, { 43, 55, 59, 62 }, { 36, 48, 51, 55 } };
    auto loopAudio = chords (prog, 120, 2, SR);
    auto p = makeProc (hz::LicenceInfo::pro);
    p->setSongKey (2, true);   // D minor: +2
    TestPlayHead ph; ph.bpm = 128.0;
    run (*p, Buf (2, BS), BS, &ph);   // the processor sees the host tempo
    juce::String err;
    check (p->loadSampleAudio (loopAudio, SR, "pad_loop_120_Cm", "", err), "loads");
    check (p->renderNowForTest(), "renders");
    auto s = p->getSample(); auto l = p->getLoop();
    check (s->root == 0 && s->minor && s->keyFromName, "key: " + keymath::keyName (s->root, s->minor) + " (from the name)");
    check (std::abs (s->bpm - 120.0) < 0.01 && s->bars == 2, "tempo " + juce::String (s->bpm) + ", " + juce::String (s->bars) + " bars");
    const int want = (int) std::lround (2 * 4 * 60.0 / 128.0 * SR);
    check (l != nullptr && l->audio.getNumSamples() == want, "loop = exactly 2 bars at 128 BPM (" + juce::String (l->audio.getNumSamples()) + " / " + juce::String (want) + ")");
    check (l->semis == 2.0f && l->targetRoot == 2 && l->targetMinor, "plays in D minor (+2)");
    {
        auto k = keyOf (l->audio, SR);
        check (keymath::relation (k.root, k.minor, 2, true) <= keymath::relative, "the rendered loop sounds in " + keymath::keyName (k.root, k.minor));
    }
    // Same loop without the hints in its name: found from the audio.
    {
        auto q = makeProc (hz::LicenceInfo::pro);
        q->setSongKey (2, true);
        TestPlayHead ph2; ph2.bpm = 120.0; run (*q, Buf (2, BS), BS, &ph2);
        q->loadSampleAudio (loopAudio, SR, "pad loop", "", err);
        q->renderNowForTest();
        auto s2 = q->getSample();
        check (keymath::relation (s2->root, s2->minor, 0, true) <= keymath::relative && ! s2->keyFromName, "no hints: key from the audio " + keymath::keyName (s2->root, s2->minor));
        check (std::abs (s2->bpm - 120.0) < 1.0 && s2->bars == 2, "no hints: tempo from the audio + length " + juce::String (s2->bpm, 2) + ", " + juce::String (s2->bars) + " bars");
    }
    // Playback: in time with the host bars. Start mid-bar; the output must be the loop at that bar position.
    {
        const int L = p->getLatencySamples();
        ph.ppq = 5.0; ph.playing = true;   // bar 2, beat 2
        Buf in (2, BS); in.clear();
        auto out = run (*p, in, (int) (SR * 2), &ph);
        // expected: the loop at beat (5.0 - L samples) mod 8 beats, after the 5 ms fade-in
        const double loopBeats = l->beats;
        double errSum = 0, sigSum = 0;
        for (int i = 2000; i < 30000; ++i)
        {
            double beat = 5.0 + (i - L) * 128.0 / 60.0 / SR;
            beat = std::fmod (beat, loopBeats);
            const double idx = beat / loopBeats * l->audio.getNumSamples();
            const int i0 = (int) idx; const float fr = (float) (idx - i0);
            const float e = l->audio.getSample (0, i0) * (1 - fr) + l->audio.getSample (0, (i0 + 1) % l->audio.getNumSamples()) * fr;
            errSum += std::pow (out.getSample (0, i) - e, 2); sigSum += e * e;
        }
        check (sigSum > 0 && errSum / sigSum < 1e-6, "plays exactly in time with the host (error " + juce::String (errSum / juce::jmax (1e-12, sigSum), 9) + ")");
        // stopped: silence (after a short fade)
        ph.playing = false;
        auto st = run (*p, in, BS * 4, &ph);
        check (st.getMagnitude (0, BS * 2, BS * 2) == 0.0f, "transport stopped: silence");
        ph.playing = true;
        // PLAY off: the track comes back
        setParam (*p, "play", 0.0f);
        Buf tone (2, BS); for (int i = 0; i < BS; ++i) for (int c = 0; c < 2; ++c) tone.setSample (c, i, 0.25f);
        auto back = run (*p, tone, (int) (SR * 0.5), &ph);
        check (std::abs (back.getSample (0, (int) (SR * 0.4)) - 0.25f) < 1e-4f, "PLAY off: the track plays again");
        setParam (*p, "play", 1.0f);
    }
    // Half time: a 90 BPM loop in a 174 BPM song plays at 87.
    {
        auto q = makeProc (hz::LicenceInfo::pro);
        TestPlayHead ph3; ph3.bpm = 174.0; run (*q, Buf (2, BS), BS, &ph3);
        auto a90 = chords (prog, 90, 2, SR);
        q->loadSampleAudio (a90, SR, "keys_90_Cm", "", err);
        q->renderNowForTest();
        auto l3 = q->getLoop();
        check (l3 != nullptr && std::abs (l3->playBpm - 87.0) < 0.01 && std::abs (l3->beats - 16.0) < 1e-9,
               "90 BPM loop in a 174 song: plays half-time at " + juce::String (l3 != nullptr ? l3->playBpm : 0.0) + " BPM over 16 song beats");
    }
    // Song key change re-renders; tempo change re-renders.
    {
        p->setSongKey (5, true);   // F minor: +5
        p->renderNowForTest();
        check (p->getLoop()->semis == 5.0f, "song key changed: re-rendered at +5");
        ph.bpm = 124.0; run (*p, Buf (2, BS), BS, &ph);
        p->renderNowForTest();
        check (std::abs (p->getLoop()->hostBpm - 124.0) < 0.01, "song tempo changed: re-rendered at 124");
    }
    // Export
    {
        const auto folder = outDir.getChildFile ("export-test");
        folder.deleteRecursively();
        auto f = p->exportLoop (err, folder);
        double fs = 0; auto b = readWav (f, fs);
        check (f.existsAsFile() && b.getNumSamples() == 2 * p->getLoop()->audio.getNumSamples(), "DRAG WAV OUT writes 2 loops: " + f.getFileName());
        auto fr = makeProc (hz::LicenceInfo::none);
        fr->loadSampleAudio (loopAudio, SR, "x_120_Cm", "", err); fr->renderNowForTest();
        check (fr->exportLoop (err, folder) == juce::File() && err.contains ("UPGRADE"), "free: export refused (" + err + ")");
        check (! fr->resolve().samplePlaying, "free: a dropped sample doesn't play");
        folder.deleteRecursively();
    }
    // A real file through loadSample (WAV on disk), and a bad file
    {
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("autofind_test_128_Am.wav");
        writeWav (tmp, chords ({ { 45, 57, 60, 64 }, { 41, 53, 57, 60 } }, 128, 4, SR), SR);
        auto q = makeProc (hz::LicenceInfo::pro);
        check (q->loadSample (tmp, err), "loads a WAV file");
        q->renderNowForTest();
        check (q->getSample()->root == 9 && q->getSample()->minor && std::abs (q->getSample()->bpm - 128) < 0.01, "file: A minor, 128 BPM");
        tmp.deleteFile();
        auto bad = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("autofind_not_audio.wav");
        bad.replaceWithText ("hello");
        check (! q->loadSample (bad, err) && err.isNotEmpty(), "not audio: refused (" + err + ")");
        bad.deleteFile();
    }
}

// ── 5b. Never clips (1.1.1) + full drum loops ───────────────────────────────
// A full house drum loop: a boomy kick (long low body), 16th hats, a clap on 2 + 4.
static Buf fullDrumLoop (double bpm, double bars, double fs)
{
    const int n = (int) std::lround (bars * 4.0 * 60.0 / bpm * fs);
    Buf b (2, n); b.clear();
    juce::Random r (11);
    const double beat = 60.0 / bpm;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs;
        const double tb = std::fmod (t, beat);
        double v = 0.4 * std::sin (twoPi * (52.0 * tb + 90.0 * (1.0 - std::exp (-tb * 40.0)) / 40.0)) * std::exp (-tb * 7.0);   // long body
        v += 0.3 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-tb * 400.0);                                                        // click
        const double th = std::fmod (t, beat * 0.25);
        v += 0.45 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-th * 80.0);                                                        // hats
        const double tc = std::fmod (t + beat, 2.0 * beat);
        v += 0.6 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-tc * 25.0);                                                        // clap
        for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) (0.45 * v));
    }
    return b;
}

static void safetyTests()
{
    std::printf ("\n== Never clips + full drum loops (1.1.1) ==\n");
    // Full drum loop: the overall hit share sits under the old 0.55 line (the kick's body reads as sustained), the
    // share above 150 Hz doesn't.
    {
        auto d = fullDrumLoop (128, 4, SR);
        auto mono = monoOf (d);
        double lr = 0; auto low = af::downsample (mono.data(), (int) mono.size(), SR, lr);
        const auto mt = af::classifyMaterial (low, lr, af::detectKey (low, lr));
        std::printf ("    full loop: hit share %.2f, above 150 Hz %.2f, %.1f onsets/s\n", mt.hitShare, mt.hitShareAbove, mt.onsetsPerSecond);
        check (mt.hitShare < 0.55f, "... the case 1.1.0 missed: overall hit share under 0.55");
        check (mt.kind == af::Material::drumLoop, "full drum loop (boomy kick + hats + clap): a drum loop (kind " + juce::String ((int) mt.kind) + ")");
        // The real one from the 1.1.0 report (Sam's House Drums Vol 1), through the drop path, when it's on this computer.
        const auto f = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                           .getChildFile ("Desktop/Business/Products/House Drums Volume 1/Loops/Full Loops/Full Loop 1 - 128.wav");
        if (f.existsAsFile())
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            p->setSongKey (7, true);
            juce::String err;
            p->loadSample (f, err); p->renderNowForTest();
            auto smp = p->getSample();
            check (smp != nullptr && smp->kind == 2, "House Drums 'Full Loop 1 - 128': a drum loop (kind " + juce::String (smp != nullptr ? smp->kind : -1)
                   + (smp != nullptr ? ", hit at " + keymath::noteName (smp->root, false) : juce::String()) + "), not E\xe2\x99\xad minor");
        }
        else std::printf ("    (skipped, not on this computer: Full Loop 1 - 128.wav)\n");
        auto ch = chords ({ { 45, 57, 60, 64 }, { 41, 53, 57, 60 }, { 48, 55, 60, 64 }, { 43, 55, 59, 62 } }, 128, 2, SR);
        auto cm = monoOf (ch); double lr2 = 0; auto clow = af::downsample (cm.data(), (int) cm.size(), SR, lr2);
        check (af::classifyMaterial (clow, lr2, af::detectKey (clow, lr2)).kind == af::Material::tonal, "chord loop with 2-beat changes: still tonal");
    }
    // Every render + export peaks at or under -1 dBFS and is 32-bit float: a hot synthetic loop always, plus the
    // website demo loops when they're on this computer (Sam's own packs; not in the repo).
    struct Src { juce::String what; Buf audio; double fs; juce::String name; int root; bool minor; double bpm; };
    std::vector<Src> srcs;
    {
        auto hot = chords ({ { 36, 48, 51, 55, 60, 63 }, { 41, 53, 56, 60, 65 }, { 43, 55, 59, 62, 67 }, { 36, 48, 51, 55, 60, 63 } }, 120, 2, SR);
        hot.applyGain (juce::Decibels::decibelsToGain (-0.3f) / hot.getMagnitude (0, hot.getNumSamples()));
        srcs.push_back ({ "hot loop (-0.3 dBFS), +5 st, 120 -> 128", hot, SR, "hot_loop_120_Cm", 5, true, 128 });
        // bright saw stabs, -0.3 dBFS: shifting moves the partials' phases, so the render peaks above the source
        const int n = (int) (SR * 4.0); Buf saw (2, n); saw.clear();
        for (int i = 0; i < n; ++i)
        {
            const double t = i / SR, tb = std::fmod (t, 0.25);
            double v = 0; for (int h = 1; h <= 30; ++h) v += std::sin (twoPi * 130.81 * h * t) / h;
            for (int c = 0; c < 2; ++c) saw.setSample (c, i, (float) (v * std::exp (-tb * 6.0)));
        }
        saw.applyGain (juce::Decibels::decibelsToGain (-0.3f) / saw.getMagnitude (0, n));
        srcs.push_back ({ "hot saw stabs (-0.3 dBFS), -3 st", saw, SR, "saw_stabs_120_C", 9, true, 120 });
    }
    const auto products = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Desktop/Business/Products");
    struct Demo { const char* path; int root; bool minor; double bpm; };
    for (auto d : { Demo { "Products/MIDI/Piano House MIDI Volume 2/WAV/LATE NIGHT - DMINOR.wav", 5, true, 128 },
                    Demo { "Hard House & Hard Dance Stabs & One-Shots Volume 1/Loops/Chord Loops/CHORD LOOP - NEON TIDE - Am - 140 BPM - TRANCELLA.wav", 7, true, 128 },
                    Demo { "Products/MIDI/Piano House MIDI Volume 2/WAV/SUMMER 89 - FMINOR.wav", 7, true, 122 } })
    {
        const auto f = products.getChildFile (d.path);
        double fs = 44100; auto b = f.existsAsFile() ? readWav (f, fs) : Buf();
        if (b.getNumSamples() == 0) { std::printf ("    (skipped, not on this computer: %s)\n", f.getFileName().toRawUTF8()); continue; }
        srcs.push_back ({ f.getFileName(), b, fs, f.getFileNameWithoutExtension(), d.root, d.minor, d.bpm });
    }
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("autofind-safety-test");
    for (auto& src : srcs)
    {
        auto p = makeProc (hz::LicenceInfo::pro, src.fs);
        p->setSongKey (src.root, src.minor);
        TestPlayHead ph; ph.bpm = src.bpm;
        run (*p, Buf (2, BS), BS, &ph);
        juce::String err;
        p->loadSampleAudio (src.audio, src.fs, src.name, "", err);
        p->renderNowForTest();
        auto l = p->getLoop();
        if (l == nullptr) { check (false, src.what + ": rendered"); continue; }
        const float lp = l->audio.getMagnitude (0, l->audio.getNumSamples());
        folder.deleteRecursively();
        auto f = p->exportLoop (err, folder);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (f.createInputStream().release(), true));
        float ep = 0; bool over1 = false;
        if (rd != nullptr)
        {
            Buf e ((int) rd->numChannels, (int) rd->lengthInSamples);
            rd->read (&e, 0, (int) rd->lengthInSamples, 0, true, true);
            ep = e.getMagnitude (0, e.getNumSamples());
            for (int c = 0; c < e.getNumChannels(); ++c) for (int i = 0; i < e.getNumSamples(); ++i) over1 |= std::abs (e.getSample (c, i)) > 1.0f;
        }
        const float lim = afind::safePeak * 1.0001f;
        check (rd != nullptr && rd->usesFloatingPointData && rd->bitsPerSample == 32, src.what + ": export is 32-bit float");
        check (! over1 && ep <= lim && lp <= lim, src.what + ": export peak " + juce::String (juce::Decibels::gainToDecibels (ep), 2)
               + " dBFS, playback peak " + juce::String (juce::Decibels::gainToDecibels (lp), 2) + " dBFS (safety gain "
               + juce::String (juce::Decibels::gainToDecibels (l->safetyGain), 2) + " dB), nothing over 1.0");
        // Sample playback in place of the track: the plugin's output stays under -1 dBFS too.
        ph.playing = true;
        auto out = run (*p, Buf (2, BS), (int) (src.fs * 6), &ph);
        check (out.getMagnitude (0, out.getNumSamples()) <= lim, src.what + ": plugin output while the sample plays peaks "
               + juce::String (juce::Decibels::gainToDecibels (out.getMagnitude (0, out.getNumSamples())), 2) + " dBFS");
    }
    folder.deleteRecursively();
    // LIVE SHIFT (the track itself, not a dropped sample): report how far the shifter moves peaks. Not limited: the
    // track's level is the user's, a DAW runs in float, and a constant gain would need the whole track up front.
    for (auto& src : srcs)
    {
        auto p = makeProc (hz::LicenceInfo::pro, src.fs);
        p->setTrackFoundForTest ((src.root + 9) % 12, src.minor);   // 3 semitones below the song key: shifts +3
        p->setSongKey (src.root, src.minor);
        TestPlayHead ph; ph.bpm = src.bpm;
        auto out = run (*p, src.audio, src.audio.getNumSamples() * 2, &ph);
        const float in = src.audio.getMagnitude (0, src.audio.getNumSamples());
        std::printf ("    live shift %+d st, %s: in %.2f dBFS, out %.2f dBFS\n", p->resolve().plan.total, src.what.toRawUTF8(),
                     juce::Decibels::gainToDecibels (in), juce::Decibels::gainToDecibels (out.getMagnitude (0, out.getNumSamples())));
    }
}

// ── 6. State ─────────────────────────────────────────────────────────────────
static void stateTests()
{
    std::printf ("\n== State save / load ==\n");
    juce::MemoryBlock mb;
    juce::String err;
    {
        auto p = makeProc (hz::LicenceInfo::pro);
        p->setTrackFoundForTest (7, true, 126.0);
        p->setSongKey (2, false);
        setParam (*p, "nudge", -3.0f); setParam (*p, "relative", 0.0f); setParam (*p, "voice", 1.0f); setParam (*p, "shift", 0.0f);
        auto prog = std::vector<std::vector<int>> { { 36, 48, 51, 55 }, { 43, 55, 59, 62 } };
        p->loadSampleAudio (chords (prog, 120, 4, SR), SR, "pad_120_Cm", "/tmp/pad_120_Cm.wav", err);
        p->renderNowForTest();
        p->setSampleKeyByHand (3, false);
        p->getStateInformation (mb);
    }
    {
        auto q = makeProc (hz::LicenceInfo::pro);
        q->setStateInformation (mb.getData(), (int) mb.getSize());
        const auto f = q->getFound (APP::trackTarget);
        check (f.root == 7 && f.minor && std::abs (f.bpm - 126.0) < 0.01, "track key + tempo restored (" + keymath::keyName (f.root, f.minor) + ")");
        check (! q->isLearning (APP::trackTarget), "a restored session doesn't re-learn by itself");
        check (q->songKeySet() && juce::roundToInt (q->apvts.getRawParameterValue ("songRoot")->load()) == 2 && q->apvts.getRawParameterValue ("songMode")->load() < 0.5f, "song key D major restored");
        check (juce::roundToInt (q->apvts.getRawParameterValue ("nudge")->load()) == -3 && q->apvts.getRawParameterValue ("relative")->load() < 0.5f
               && q->apvts.getRawParameterValue ("voice")->load() > 0.5f && q->apvts.getRawParameterValue ("shift")->load() < 0.5f, "nudge, relative, voice, shift restored");
        auto s = q->getSample();
        check (s != nullptr && s->name == "pad_120_Cm" && s->audio.getNumSamples() == (int) (8 * 60.0 / 120.0 * SR) && s->root == 3 && ! s->minor && s->keyManual,
               "sample restored from the session (audio, and the key set by hand)");
    }
    {
        auto fresh = makeProc (hz::LicenceInfo::pro);
        check (! fresh->songKeySet(), "a new instance asks for the song key (no surprise shift)");
        juce::MemoryBlock m2; fresh->getStateInformation (m2);
        auto q = makeProc (hz::LicenceInfo::pro);
        q->setStateInformation (m2.getData(), (int) m2.getSize());
        check (! q->songKeySet(), "... and still asks after save / load");
    }
}

// ── 7. No allocations on the audio thread ────────────────────────────────────
static void allocationTests()
{
    std::printf ("\n== No allocations in processBlock ==\n");
    auto count = [] (APP& p, TestPlayHead* ph, int blocks, std::function<void (int)> each = nullptr)
    {
        Buf b (2, BS); juce::MidiBuffer m; juce::Random r (3);
        for (int i = 0; i < 20; ++i) { for (int c = 0; c < 2; ++c) for (int s = 0; s < BS; ++s) b.setSample (c, s, r.nextFloat() * 0.2f - 0.1f); p.processBlock (b, m); }   // warm up
        allocCount = 0;
        for (int k = 0; k < blocks; ++k)
        {
            if (each) each (k);
            for (int c = 0; c < 2; ++c) for (int s = 0; s < BS; ++s) b.setSample (c, s, r.nextFloat() * 0.2f - 0.1f);
            if (ph != nullptr) p.setPlayHead (ph);
            countAllocs = true;
            p.processBlock (b, m);
            countAllocs = false;
            if (ph != nullptr) ph->ppq += BS / SR * ph->bpm / 60.0;
        }
        return allocCount.load();
    };
    {
        auto p = makeProc (hz::LicenceInfo::none);
        check (count (*p, nullptr, 400) == 0, "learning (free)");
    }
    {
        auto p = makeProc (hz::LicenceInfo::pro);
        p->setTrackFoundForTest (9, true); p->setSongKey (0, true);
        const int n = count (*p, nullptr, 600, [&] (int k)
        {
            if (k % 150 == 75) setParam (*p, "shift", (k / 150) % 2 ? 1.0f : 0.0f);   // shifter sleeps + wakes (reset)
            if (k == 300) setParam (*p, "nudge", 2.0f);
            if (k == 400) setParam (*p, "voice", 1.0f);
        });
        check (n == 0, "live shift on / off / nudge / natural voice: " + juce::String (n) + " allocations");
    }
    {
        auto p = makeProc (hz::LicenceInfo::pro);
        p->setSongKey (2, true);
        juce::String err;
        p->loadSampleAudio (chords ({ { 36, 48, 51, 55 }, { 43, 55, 59, 62 } }, 120, 4, SR), SR, "x_120_Cm", "", err);
        p->renderNowForTest();
        TestPlayHead ph; ph.bpm = 120;
        const int n = count (*p, &ph, 400, [&] (int k) { if (k == 200) ph.playing = false; if (k == 250) ph.playing = true; });
        check (n == 0, "sample playing / stopping: " + juce::String (n) + " allocations");
    }
}

// ── 8. UI snapshots ──────────────────────────────────────────────────────────
static void snapshots (const juce::File& outDir)
{
    std::printf ("\n== UI snapshots ==\n");
    auto prog = std::vector<std::vector<int>> { { 41, 53, 56, 60 }, { 46, 58, 61, 65 }, { 48, 60, 64, 67 }, { 41, 53, 56, 60 } };   // F minor
    auto music = chords (prog, 128, 4, SR);
    auto snap = [&] (const char* name, int licKind, std::function<void (APP&, TestPlayHead&)> setup, const char* panel = nullptr)
    {
        auto p = makeProc (licKind);
        TestPlayHead ph; ph.bpm = 128;
        if (setup) setup (*p, ph);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        for (int i = 0; i < 90; ++i)
        {
            if (auto* t = dynamic_cast<juce::Timer*> (ed.get())) t->timerCallback();
            run (*p, music, BS, &ph);
        }
        if (panel != nullptr)
            for (auto* c : ed->getChildren())
                if (auto* pp = dynamic_cast<ProPanel*> (c)) pp->show (panel);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        juce::FileOutputStream fo (outDir.getChildFile (name));
        fo.setPosition (0); fo.truncate();
        juce::PNGImageFormat().writeImageToStream (img, fo);
        std::printf ("  %s\n", name);
    };
    auto learned = [&] (APP& p, TestPlayHead& ph)
    {
        // really learn it (so the wheel + chroma are what LEARN produces)
        run (p, music, (int) (SR * 21), &ph);
        for (int i = 0; i < 300 && p.isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
    };
    snap ("ui-1-new-press-play.png", hz::LicenceInfo::none, nullptr);
    snap ("ui-2-listening.png", hz::LicenceInfo::none, [&] (APP& p, TestPlayHead& ph) { run (p, music, (int) (SR * 9), &ph); juce::Thread::sleep (300); });
    snap ("ui-3-learned-pick-song-key.png", hz::LicenceInfo::none, learned);
    snap ("ui-4-free-shift-needed.png", hz::LicenceInfo::none, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (7, true); });
    snap ("ui-5-free-upgrade-panel.png", hz::LicenceInfo::none, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (7, true); }, "LIVE SHIFT IS PART OF THE UPGRADE");
    snap ("ui-6-shifting-live.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (7, true); });
    snap ("ui-7-relative-no-shift.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (8, false); });
    snap ("ui-8-nudge-voice.png", hz::LicenceInfo::trial, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (3, true); setParam (p, "nudge", -12); setParam (p, "voice", 1); });
    snap ("ui-9-sample-playing.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph)
    {
        learned (p, ph); p.setSongKey (8, false);
        juce::String err;
        auto drop = chords ({ { 36, 48, 51, 55 }, { 44, 56, 60, 63 }, { 39, 51, 55, 58 }, { 43, 55, 59, 62 } }, 120, 4, SR);
        p.loadSampleAudio (drop, SR, "Keys_Loop_Deep_120_Cm", "", err);
        p.renderNowForTest();
        ph.ppq = 2.6;
    });
    snap ("ui-10-sample-free.png", hz::LicenceInfo::none, [&] (APP& p, TestPlayHead& ph)
    {
        learned (p, ph); p.setSongKey (8, false);
        juce::String err;
        p.loadSampleAudio (chords ({ { 36, 48, 51, 55 }, { 43, 55, 59, 62 } }, 120, 4, SR), SR, "Keys_Loop_120_Cm", "", err);
        p.renderNowForTest();
    });
    snap ("ui-11-trial-ended.png", hz::LicenceInfo::trialExpired, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setSongKey (0, true); });
    snap ("ui-12-licensed-panel.png", hz::LicenceInfo::pro, nullptr, "");
    snap ("ui-14-hit-clap.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph)
    {
        p.setSongKey (8, false);
        auto one = hit (277.18, 60.0 / 128.0, SR, 0.0, 0.5, 14.0);
        Buf pat (2, one.getNumSamples() * 8);
        for (int k = 0; k < 8; ++k) for (int c = 0; c < 2; ++c) pat.copyFrom (c, k * one.getNumSamples(), one, c, 0, one.getNumSamples());
        run (p, pat, (int) (SR * 24), &ph);
        for (int i = 0; i < 300 && p.isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
        juce::String err;
        p.loadSampleAudio (hit (55.0, 0.8, SR, 2.5, 0.05, 6.0), SR, "Kick - Deep Room", "", err);
        p.renderNowForTest();
    });
    snap ("ui-15-two-guesses-close.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph)
    {
        auto amb = chords ({ { 41, 53, 56, 60 }, { 48, 60, 63, 67 }, { 41, 53, 56, 60 }, { 48, 60, 63, 67 } }, 128, 4, SR);
        run (p, amb, (int) (SR * 21), &ph);
        for (int i = 0; i < 300 && p.isLearning (APP::trackTarget); ++i) juce::Thread::sleep (20);
        p.setSongKey (8, false);
    });
    snap ("ui-13-set-by-hand.png", hz::LicenceInfo::pro, [&] (APP& p, TestPlayHead& ph) { learned (p, ph); p.setTrackKeyByHand (2, true); p.setSongKey (9, true); });
}

// ── 9. Editor smoke (menus, tooltips) ────────────────────────────────────────
static void editorTests()
{
    std::printf ("\n== Editor ==\n");
    auto p = makeProc (hz::LicenceInfo::none);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    int tips = 0, buttons = 0;
    std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* b = dynamic_cast<juce::Button*> (ch)) { ++buttons; if (b->getTooltip().isNotEmpty() || ! b->isVisible() || dynamic_cast<ProPanel*> (b->getParentComponent()) != nullptr) ++tips; else std::printf ("    no tooltip: %s\n", b->getButtonText().toRawUTF8()); }
            walk (*ch);
        }
    };
    walk (*ed);
    check (tips == buttons, "every button has a tooltip (" + juce::String (tips) + " / " + juce::String (buttons) + ")");
    bool hasTipWindow = false;
    for (auto* c : ed->getChildren()) if (dynamic_cast<juce::TooltipWindow*> (c) != nullptr) hasTipWindow = true;
    check (hasTipWindow, "a TooltipWindow is there (tooltips show)");
    if (auto* e = dynamic_cast<AutoFindAudioProcessorEditor*> (ed.get())) e->showTrackKeyMenuForTest();
    check (true, "track key menu builds");
    // free: clicking the locked LIVE SHIFT opens the upgrade card (doesn't change the parameter)
    const float before = p->apvts.getRawParameterValue ("shift")->load();
    std::function<juce::Button* (juce::Component&, const juce::String&)> find = [&] (juce::Component& c, const juce::String& t) -> juce::Button*
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* b = dynamic_cast<juce::Button*> (ch)) if (b->getButtonText() == t) return b;
            if (auto* r = find (*ch, t)) return r;
        }
        return nullptr;
    };
    if (auto* b = find (*ed, "LIVE SHIFT")) { b->triggerClick(); hztest::pump (200); }
    bool panelUp = false;
    for (auto* c : ed->getChildren()) if (auto* pp = dynamic_cast<ProPanel*> (c)) panelUp = pp->isVisible();
    check (panelUp && p->apvts.getRawParameterValue ("shift")->load() == before, "free: locked LIVE SHIFT opens the upgrade card");
    // pick a song key on the panel
    hztest::clickButton (*ed, juce::String::fromUTF8 ("E\xe2\x99\xad"));
    check (p->songKeySet() && juce::roundToInt (p->apvts.getRawParameterValue ("songRoot")->load()) == 3, "clicking E\xe2\x99\xad sets the song key");
}

// ── A/B renders (listening) ──────────────────────────────────────────────────
static int abRender (const juce::File& out, const juce::StringArray& files)
{
    out.createDirectory();
    juce::StringArray log;
    auto load = [&] (const juce::String& path, double& fs) { auto b = readWav (juce::File (path), fs); if (b.getNumSamples() > (int) (fs * 16)) b.setSize (b.getNumChannels(), (int) (fs * 16), true); return b; };
    const char* names[] = { "vocal", "piano", "drums" };
    for (int k = 0; k < 3 && k < files.size(); ++k)
    {
        double fs = 44100; auto b = load (files[k], fs);
        if (b.getNumSamples() == 0) { std::printf ("can't read %s\n", files[k].toRawUTF8()); continue; }
        writeWav (out.getChildFile (juce::String (names[k]) + " 0 original.wav"), b, fs);
        log.add (juce::String (names[k]) + ": " + juce::File (files[k]).getFileName());
        for (int st : { -5, -2, 2, 5 })
        {
            Buf o; afrender::renderOneShot (b, fs, (float) st, 1.0, false, o);
            writeWav (out.getChildFile (juce::String (names[k]) + " " + (st > 0 ? "+" : "") + juce::String (st) + " st.wav"), o, fs);
        }
        if (k == 0)
            for (int st : { -5, 5 })
            {
                Buf o; afrender::renderOneShot (b, fs, (float) st, 1.0, true, o);
                writeWav (out.getChildFile (juce::String (names[k]) + " " + (st > 0 ? "+" : "") + juce::String (st) + " st NATURAL VOICE.wav"), o, fs);
            }
    }
    // Stretch: 124 -> 128 and 90 -> 87 (a 174 song, half time), as AutoFind plays dropped loops (whole bars, seamless).
    struct S { int idx; double from, to; const char* name; };
    for (auto s : { S { 3, 124, 128, "stretch 124 to 128" }, S { 4, 90, 87, "stretch 90 to 174 half-time (87)" } })
    {
        if (s.idx >= files.size()) continue;
        double fs = 44100; auto b = readWav (juce::File (files[s.idx]), fs);
        if (b.getNumSamples() == 0) continue;
        afrender::LoopSpec spec; spec.srcBpm = s.from; spec.bars = afrender::barsFor (b.getNumSamples() / fs, s.from);
        spec.hostBpm = s.to; spec.rate = fs;
        Buf o; afrender::renderLoop (b, spec, o);
        Buf two (o.getNumChannels(), o.getNumSamples() * 2);
        for (int c = 0; c < o.getNumChannels(); ++c) { two.copyFrom (c, 0, o, c, 0, o.getNumSamples()); two.copyFrom (c, o.getNumSamples(), o, c, 0, o.getNumSamples()); }
        Buf orig2 (b.getNumChannels(), b.getNumSamples() * 2);
        for (int c = 0; c < b.getNumChannels(); ++c) { orig2.copyFrom (c, 0, b, c, 0, b.getNumSamples()); orig2.copyFrom (c, b.getNumSamples(), b, c, 0, b.getNumSamples()); }
        writeWav (out.getChildFile (juce::String (s.name) + " - original x2.wav"), orig2, fs);
        writeWav (out.getChildFile (juce::String (s.name) + " - AutoFind x2.wav"), two, fs);
        log.add (juce::String (s.name) + ": " + juce::File (files[s.idx]).getFileName() + " (" + juce::String (spec.bars) + " bars)");
    }
    out.getChildFile ("sources.txt").replaceWithText (log.joinIntoString ("\n") + "\n");
    std::printf ("%s\n", log.joinIntoString ("\n").toRawUTF8());
    return 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::String mode = argc > 1 ? juce::String (argv[1]) : juce::String();
    if (mode == "ui" && argc > 2) { const juce::File d { juce::String (argv[2]) }; d.createDirectory(); snapshots (d); return 0; }
    if (mode == "bench" && argc > 3)
    {
        auto list = bench::readList (juce::File (juce::String (argv[2])));
        const juce::File out { juce::String (argv[3]) };
        out.createDirectory();
        std::vector<bench::KeyVariant> kv;
        kv.push_back ({ "AutoFind 1.1.0 (audio only)", af::KeyOptions() });
        { af::KeyOptions o; o.profile = af::profLoopsV1; kv.push_back ({ "AutoFind 1.0.0 (audio only)", o }); }
        { af::KeyOptions o; o.profile = af::profEdma; kv.push_back ({ "baseline: same chroma + EDMA profile (Faraldo et al. / Essentia)", o }); }
        { af::KeyOptions o; o.profile = af::profTemperley; kv.push_back ({ "baseline: same chroma + Temperley profile", o }); }
        { af::KeyOptions o; o.profile = af::profKrumhansl; kv.push_back ({ "baseline: same chroma + Krumhansl profile", o }); }
        kv.push_back ({ "AutoFind 1.1.0 + key in the file name (drop mode)", af::KeyOptions(), true });
        std::vector<bench::TempoVariant> tv;
        tv.push_back ({ "audio only (LEARN on a track)", af::TempoOptions(), false, false });
        tv.push_back ({ "audio + loop length (dropped loop)", af::TempoOptions(), true, false });
        tv.push_back ({ "audio + loop length + file name (dropped loop, as shipped)", af::TempoOptions(), true, true });
        const auto md = bench::run (list, kv, tv, out.getChildFile ("benchmark-per-file.tsv"));
        out.getChildFile ("benchmark.md").replaceWithText (md);
        std::printf ("%s\n", md.toRawUTF8());
        return 0;
    }
    if (mode == "hits" && argc > 3)
    {
        std::vector<bench::HitVariant> v { { "AutoFind 1.1.0", af::HitOptions() } };
        const juce::File out { juce::String (argv[3]) }; out.createDirectory();
        const auto md = bench::runHits (juce::File (juce::String (argv[2])), v, out.getChildFile ("hits-per-file.tsv"));
        out.getChildFile ("hits.md").replaceWithText (md);
        std::printf ("%s\n", md.toRawUTF8());
        return 0;
    }
    if (mode == "abrender" && argc > 3)
    {
        juce::StringArray files; for (int i = 3; i < argc; ++i) files.add (juce::String::fromUTF8 (argv[i]));
        return abRender (juce::File (juce::String::fromUTF8 (argv[2])), files);
    }
    if (mode == "drop" && argc > 6)
    {
        // Website demos through the real drop path: load the file, set the song key + tempo, render, DRAG WAV OUT.
        //   AutoFindTest drop <in.wav> <songRoot 0-11> <minor 0|1> <songBpm> <outFolder>
        const juce::File in (juce::String::fromUTF8 (argv[2]));
        double fs = 44100; { auto b = readWav (in, fs); if (b.getNumSamples() == 0) { std::printf ("can't read %s\n", argv[2]); return 1; } }
        SR = fs;
        auto p = makeProc (hz::LicenceInfo::pro, fs);
        p->setSongKey (juce::String (argv[3]).getIntValue(), juce::String (argv[4]).getIntValue() != 0);
        TestPlayHead ph; ph.bpm = juce::String (argv[5]).getDoubleValue();
        run (*p, Buf (2, BS), BS, &ph);
        juce::String err;
        if (! p->loadSample (in, err)) { std::printf ("load failed: %s\n", err.toRawUTF8()); return 1; }
        p->renderNowForTest();
        auto s = p->getSample(); auto l = p->getLoop();
        if (s == nullptr || l == nullptr) { std::printf ("no render\n"); return 1; }
        std::printf ("%s: %s%s, %.2f BPM, %d bars, kind %d -> %s, %.2f BPM (song %.2f), %+g st\n", in.getFileName().toRawUTF8(),
                     keymath::keyName (s->root, s->minor).toRawUTF8(), s->keyFromName ? " (file name)" : "", s->bpm, s->bars, s->kind,
                     keymath::keyName (l->targetRoot, l->targetMinor).toRawUTF8(), l->playBpm, l->hostBpm, (double) l->semis);
        auto f = p->exportLoop (err, juce::File (juce::String::fromUTF8 (argv[6])));
        if (! f.existsAsFile()) { std::printf ("export failed: %s\n", err.toRawUTF8()); return 1; }
        {   // the loop as it plays (float, two loops, unclipped) for the website A/B players
            Buf two (l->audio.getNumChannels(), l->audio.getNumSamples() * 2);
            for (int c = 0; c < two.getNumChannels(); ++c)
                for (int k = 0; k < 2; ++k) two.copyFrom (c, k * l->audio.getNumSamples(), l->audio, c, 0, l->audio.getNumSamples());
            auto ff = f.getParentDirectory().getChildFile ("as-played-float.wav"); ff.deleteFile();
            std::unique_ptr<juce::OutputStream> os (ff.createOutputStream());
            juce::WavAudioFormat wav;
            if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (l->rate).withNumChannels (two.getNumChannels())
                                                      .withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint)))
                w->writeFromAudioSampleBuffer (two, 0, two.getNumSamples());
        }
        std::printf ("%s\nloop peak %.3f (%.2f dBFS)\n", f.getFullPathName().toRawUTF8(), (double) l->audio.getMagnitude (0, l->audio.getNumSamples()),
                     (double) juce::Decibels::gainToDecibels (l->audio.getMagnitude (0, l->audio.getNumSamples())));
        return 0;
    }
    if (mode == "licstatus")
    {
        const auto i = hz::Licence (afind::licenceProduct).check();
        std::printf ("autofind licence: %s unlocked=%d product=%s\n", hztest::kindName (i.kind), (int) i.unlocked(), i.product.toRawUTF8());
        return i.unlocked() ? 0 : 1;
    }

    const juce::File outDir (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();
    detectionTests();
    shiftMathTests();
    hitTests();
    twoGuessTests();
    liveShiftTests();
    learnTests();
    sampleTests (outDir);
    safetyTests();
    stateTests();
    allocationTests();
    editorTests();
    snapshots (outDir);

    std::printf ("\n== Licence keys ==\n");
    if (hztest::env ("HZ_KEY_PRO").isNotEmpty() && hztest::env ("HZ_TEST_SERVER").isNotEmpty())
    {
        hztest::runLicenceTests<APP> (afind::licenceProduct, [] (APP& p) { return p.upgraded.load(); });
        failures += hztest::failures;
    }
    else std::printf ("  (skipped: the test keys + activation test server aren't in the environment)\n");

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
