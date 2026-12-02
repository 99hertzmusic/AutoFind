#pragma once
// AutoFind detection benchmark against labelled loops (Sam's Splice library, by path only: nothing is copied).
// The list comes from scripts/benchmark_list.py. Runs every file through the SAME detector the plugin uses,
// in several variants at once (so the audio is decoded once), on all cores.
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/Analysis.h"
#include "../Source/KeyMath.h"
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>

namespace bench
{
struct Entry { juce::String path, set, cat, tags; int root = -1, minor = -1; double bpm = 0; };

inline std::vector<Entry> readList (const juce::File& f)
{
    std::vector<Entry> v;
    juce::StringArray lines; f.readLines (lines);
    for (auto& l : lines)
    {
        auto t = juce::StringArray::fromTokens (l, "\t", "");
        if (t.size() < 6) continue;
        Entry e; e.path = t[0]; e.set = t[1]; e.root = t[2].getIntValue(); e.minor = t[3].getIntValue();
        e.bpm = t[4].getDoubleValue(); e.cat = t[5]; e.tags = t.size() > 6 ? t[6] : juce::String();
        v.push_back (e);
    }
    return v;
}

// Mono, at most maxSeconds, at the file's rate.
inline bool loadMono (const juce::File& f, std::vector<float>& mono, double& rate, double maxSeconds = 60.0)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0) return false;
    rate = r->sampleRate;
    const int n = (int) std::min<juce::int64> (r->lengthInSamples, (juce::int64) (maxSeconds * rate));
    juce::AudioBuffer<float> b ((int) r->numChannels, n);
    r->read (&b, 0, n, 0, true, true);
    mono.assign ((size_t) n, 0.0f);
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < n; ++i) mono[(size_t) i] += b.getSample (c, i) / (float) b.getNumChannels();
    return true;
}

struct KeyVariant { juce::String name; af::KeyOptions o; bool filename = false; };
struct TempoVariant { juce::String name; af::TempoOptions o; bool loop = false, filename = false; };

struct KeyTally
{
    int n = 0, exact = 0, rel = 0, fifth = 0, par = 0, top2 = 0; double mirex = 0;
    std::map<juce::String, std::pair<int, int>> top2Cat;
    std::map<juce::String, std::pair<int, int>> byCat;   // exact+relative / count
    int majN = 0, majOk = 0, minN = 0, minOk = 0;
    void add (const Entry& e, const af::KeyResult& k)
    {
        ++n;
        const auto rel = keymath::relation (k.root, k.minor, e.root, e.minor == 1);
        if (rel == keymath::same) { ++exact; mirex += 1.0; }
        if (rel == keymath::same || rel == keymath::relative) ++this->rel;
        if (rel == keymath::same || rel == keymath::relative || rel == keymath::fifth) ++fifth;
        if (rel == keymath::parallel) ++par;
        if (rel == keymath::fifth) mirex += 0.5; else if (rel == keymath::relative) mirex += 0.3; else if (rel == keymath::parallel) mirex += 0.2;
        auto& c = byCat[e.cat]; ++c.second; if (rel == keymath::same || rel == keymath::relative) ++c.first;
        const auto r2 = keymath::relation (k.altRoot, k.altMinor, e.root, e.minor == 1);
        const bool t2 = rel == keymath::same || rel == keymath::relative || r2 == keymath::same || r2 == keymath::relative;
        if (t2) ++top2;
        auto& c2 = top2Cat[e.cat]; ++c2.second; if (t2) ++c2.first;
        if (e.minor == 1) { ++minN; if (rel == keymath::same) ++minOk; } else { ++majN; if (rel == keymath::same) ++majOk; }
    }
};

struct TempoTally
{
    int n = 0, exact = 0, hd = 0, matOk = 0, matN = 0;
    std::map<juce::String, std::pair<int, int>> byCat;   // exact / count
    void add (const Entry& e, const af::TempoResult& t)
    {
        ++n;
        const bool ex = std::abs (t.bpm - e.bpm) <= 1.0;
        const bool h = ex || std::abs (t.bpm * 2 - e.bpm) <= 1.0 || std::abs (t.bpm / 2 - e.bpm) <= 1.0;
        if (ex) ++exact;
        if (h) ++hd;
        auto& c = byCat[e.cat == "drums" ? juce::String ("drums") : juce::String ("melodic")]; ++c.second; if (ex) ++c.first;
    }
};

inline juce::String pct (int a, int n) { return n > 0 ? juce::String (100.0 * a / n, 1) + "%" : juce::String ("-"); }

// Returns a markdown report; per-file results go to csvOut.
inline juce::String run (const std::vector<Entry>& list, const std::vector<KeyVariant>& kv, const std::vector<TempoVariant>& tv,
                         const juce::File& csvOut, int threads = 0)
{
    std::vector<KeyTally> kt (kv.size());
    std::vector<TempoTally> tt (tv.size());
    std::mutex lock;
    std::atomic<size_t> next { 0 };
    std::atomic<int> done { 0 }, failed { 0 };
    juce::StringArray csv;
    csv.add ("path\tcategory\ttrue_key\tfound_key\tkey_relation\tconfidence\ttrue_bpm\tfound_bpm");
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    auto worker = [&]
    {
        for (;;)
        {
            const size_t i = next++;
            if (i >= list.size()) return;
            const auto& e = list[i];
            std::vector<float> mono; double rate = 0;
            if (! loadMono (juce::File (e.path), mono, rate)) { ++failed; continue; }
            double lr = 0;
            const auto low = af::downsample (mono.data(), (int) mono.size(), rate, lr);
            const double loopSecs = (double) mono.size() / rate;
            juce::String line = e.path + "\t" + e.cat;
            std::vector<af::KeyResult> kr; std::vector<af::TempoResult> tr;
            if (e.set != "bpm")
                for (auto& v : kv)
                {
                    auto k = af::detectKey (low, lr, v.o);
                    int fr; bool fm;
                    if (v.filename && af::keyFromFilename (juce::File (e.path).getFileNameWithoutExtension().toStdString(), fr, fm)) { k.root = fr; k.minor = fm; }
                    kr.push_back (k);
                }
            if (e.set != "key")
                for (auto& v : tv)
                {
                    auto o = v.o;
                    o.loopLength = v.loop;
                    o.filenameBpm = v.filename ? af::bpmFromFilename (juce::File (e.path).getFileName().toStdString()) : 0.0;
                    tr.push_back (af::detectTempo (low, lr, o));
                }
            (void) loopSecs;
            const std::lock_guard<std::mutex> g (lock);
            for (size_t k = 0; k < kr.size(); ++k) kt[k].add (e, kr[k]);
            for (size_t k = 0; k < tr.size(); ++k) tt[k].add (e, tr[k]);
            line << "\t" << (e.root >= 0 ? keymath::keyName (e.root, e.minor == 1) : juce::String());
            if (! kr.empty())
                line << "\t" << keymath::keyName (kr[0].root, kr[0].minor) << "\t"
                     << keymath::relationName (keymath::relation (kr[0].root, kr[0].minor, e.root, e.minor == 1)) << "\t" << juce::String (kr[0].confidence, 2);
            else line << "\t\t\t";
            line << "\t" << (e.bpm > 0 ? juce::String (e.bpm) : juce::String()) << "\t" << (tr.empty() ? juce::String() : juce::String (tr.back().bpm, 2));
            csv.add (line);
            if (++done % 50 == 0) { std::printf ("  %d / %d\n", done.load(), (int) list.size()); std::fflush (stdout); }
        }
    };
    const int nt = threads > 0 ? threads : juce::jmax (1, juce::SystemStats::getNumCpus() - 1);
    std::vector<std::thread> pool;
    for (int t = 0; t < nt; ++t) pool.emplace_back (worker);
    for (auto& t : pool) t.join();
    if (csvOut != juce::File()) csvOut.replaceWithText (csv.joinIntoString ("\n") + "\n");

    juce::String md;
    md << "Files: " << (int) list.size() << " (" << failed.load() << " could not be read), "
       << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) << " s on " << nt << " threads\n\n";
    md << "### Key (" << (kt.empty() ? 0 : kt[0].n) << " melodic loops)\n\n";
    md << "| variant | exact | incl. relative | incl. relative + fifth | TOP 2 (incl. relative) | parallel (same root, other mode) | MIREX score | minor exact | major exact |\n|---|---|---|---|---|---|---|---|---|\n";
    for (size_t k = 0; k < kv.size(); ++k)
    {
        const auto& t = kt[k];
        md << "| " << kv[k].name << " | " << pct (t.exact, t.n) << " | " << pct (t.rel, t.n) << " | " << pct (t.fifth, t.n) << " | " << pct (t.top2, t.n) << " | " << pct (t.par, t.n)
           << " | " << (t.n ? juce::String (100.0 * t.mirex / t.n, 1) : juce::String ("-")) << " | " << pct (t.minOk, t.minN) << " (" << t.minN << ") | "
           << pct (t.majOk, t.majN) << " (" << t.majN << ") |\n";
    }
    if (! kt.empty())
    {
        md << "\nBy instrument (" << kv[0].name << ", exact or relative):";
        for (auto& [c, v] : kt[0].byCat) md << "  " << c << " " << pct (v.first, v.second) << " (" << v.second << ")";
        md << "\nBy instrument, TOP 2:";
        for (auto& [c, v] : kt[0].top2Cat) md << "  " << c << " " << pct (v.first, v.second);
        md << "\n";
    }
    md << "\n### Tempo (" << (tt.empty() ? 0 : tt[0].n) << " loops)\n\n| variant | exact (+-1 BPM) | incl. half / double |\n|---|---|---|\n";
    for (size_t k = 0; k < tv.size(); ++k)
        md << "| " << tv[k].name << " | " << pct (tt[k].exact, tt[k].n) << " | " << pct (tt[k].hd, tt[k].n) << " |\n";
    if (! tt.empty())
    {
        md << "\nBy type (" << tv[0].name << ", exact):";
        for (auto& [c, v] : tt[0].byCat) md << "  " << c << " " << pct (v.first, v.second) << " (" << v.second << ")";
        md << "\n";
    }
    return md;
}
// One-shot pitch benchmark. List: path <tab> pitch class <tab> type <tab> group. The label is never shown to the detector.
struct HitVariant { juce::String name; af::HitOptions o; };
inline juce::String runHits (const juce::File& listFile, const std::vector<HitVariant>& vars, const juce::File& csvOut)
{
    struct E { juce::String path, type; int pc; };
    std::vector<E> list;
    juce::StringArray lines; listFile.readLines (lines);
    for (auto& l : lines) { auto t = juce::StringArray::fromTokens (l, "\t", ""); if (t.size() >= 3) list.push_back ({ t[0], t[2], t[1].getIntValue() }); }
    struct T { int n = 0, ok = 0, semi = 0, fifth = 0, other = 0, oneShot = 0; std::map<juce::String, std::pair<int,int>> byType; };
    std::vector<T> tal (vars.size());
    std::mutex lock; std::atomic<size_t> next { 0 };
    juce::StringArray csv; csv.add ("path\ttype\tlabel\tfound_midi\tfound_note\terror_semitones\tclarity\tmaterial");
    auto worker = [&]
    {
        for (size_t i; (i = next++) < list.size();)
        {
            const auto& e = list[i];
            std::vector<float> mono; double rate;
            if (! loadMono (juce::File (e.path), mono, rate, 6.0)) continue;
            double lr0; const auto low0 = af::downsample (mono.data(), (int) mono.size(), rate, lr0);
            const auto mat = af::classifyMaterial (low0, lr0, af::detectKey (low0, lr0));
            const std::lock_guard<std::mutex> g (lock);
            for (size_t v = 0; v < vars.size(); ++v)
            {
                const auto h = af::detectHitPitch (mono, rate, vars[v].o);
                auto& t = tal[v]; ++t.n;
                double err = 99;
                if (h.valid()) { err = std::fmod (h.midi - e.pc, 12.0); if (err < 0) err += 12; if (err > 6) err -= 12; }
                const bool ok = std::abs (err) <= 0.5;
                const int r = (int) std::lround (std::abs (err));
                if (ok) ++t.ok; else if (r == 1) ++t.semi; else if (r == 5) ++t.fifth; else ++t.other;
                if (mat.kind == af::Material::oneShot) ++t.oneShot;
                auto& b = t.byType[e.type]; ++b.second; if (ok) ++b.first;
                if (v == 0)
                    csv.add (e.path + "\t" + e.type + "\t" + keymath::noteName (e.pc, false) + "\t" + juce::String (h.midi, 2) + "\t"
                             + (h.valid() ? keymath::noteName (h.pitchClass(), false) : juce::String ("-")) + "\t" + juce::String (err, 2) + "\t"
                             + juce::String (h.clarity, 2) + "\t" + juce::String ((int) mat.kind));
            }
        }
    };
    std::vector<std::thread> pool; for (int t = 0; t < 12; ++t) pool.emplace_back (worker); for (auto& t : pool) t.join();
    if (csvOut != juce::File()) csvOut.replaceWithText (csv.joinIntoString ("\n") + "\n");
    juce::String md;
    md << "| variant | within +-0.5 st | off by 1 st | off by a 4th/5th | other | read as a one-shot |\n|---|---|---|---|---|---|\n";
    for (size_t v = 0; v < vars.size(); ++v)
    {
        auto& t = tal[v];
        md << "| " << vars[v].name << " | " << pct (t.ok, t.n) << " | " << pct (t.semi, t.n) << " | " << pct (t.fifth, t.n) << " | " << pct (t.other, t.n) << " | " << pct (t.oneShot, t.n) << " |\n";
    }
    for (size_t v = 0; v < vars.size(); ++v)
    {
        md << "\nBy type (" << vars[v].name << "):";
        for (auto& [k, b] : tal[v].byType) md << "  " << k << " " << pct (b.first, b.second) << " (" << b.second << ")";
    }
    md << "\n";
    return md;
}
} // namespace bench
