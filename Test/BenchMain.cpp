// Dev-only: AutoFindBench <list.tsv> <out dir> [sweep|final] [limit]
// The same benchmark is in AutoFindTest ("bench" mode); this target builds in seconds for tuning the detector.
#include "Benchmark.h"

std::vector<bench::KeyVariant> sweepKeyVariants();
std::vector<bench::TempoVariant> sweepTempoVariants();

int main (int argc, char** argv)
{
    juce::ignoreUnused (argc);
    if (argc > 1 && juce::String (argv[1]) == "synthetic")
    {
        // Am F C G (A minor) and C G Am F (C major), harmonic tones, 2 s per chord
        const double sr = 44100;
        auto make = [&] (std::vector<std::vector<int>> chords)
        {
            std::vector<float> x;
            for (auto& ch : chords)
                for (int i = 0; i < (int) (2 * sr); ++i)
                {
                    double v = 0;
                    for (int n : ch) { const double f = 440.0 * std::pow (2.0, (n - 69) / 12.0); for (int h = 1; h <= 8; ++h) v += std::sin (2 * 3.14159265 * f * h * i / sr) / h; }
                    x.push_back ((float) (0.1 * v));
                }
            return x;
        };
        for (auto& [name, chords] : std::vector<std::pair<const char*, std::vector<std::vector<int>>>> {
                 { "A minor (Am F C G)", { { 45, 57, 60, 64 }, { 41, 57, 60, 65 }, { 48, 55, 60, 64 }, { 43, 55, 59, 62 } } },
                 { "C major (C G Am F)", { { 48, 55, 60, 64 }, { 43, 55, 59, 62 }, { 45, 57, 60, 64 }, { 41, 57, 60, 65 } } },
                 { "F minor (Fm Db Ab Eb)", { { 41, 53, 56, 60 }, { 37, 53, 56, 61 }, { 44, 51, 56, 60 }, { 39, 51, 55, 58 } } } })
        {
            auto x = make (chords);
            double lr; auto low = af::downsample (x.data(), (int) x.size(), sr, lr);
            auto k = af::detectKey (low, lr);
            std::printf ("%s -> %s  conf %.2f tuning %.1f\n  chroma:", name, keymath::keyName (k.root, k.minor).toRawUTF8(), k.confidence, k.tuningCents);
            for (float c : k.chroma) std::printf (" %.2f", c);
            std::printf ("\n");
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "material")
    {
        auto list = bench::readList (juce::File (juce::String (argv[2])));
        juce::StringArray out; std::mutex m; std::atomic<size_t> next { 0 };
        auto work = [&]
        {
            for (size_t i; (i = next++) < list.size();)
            {
                std::vector<float> mono; double rate;
                if (! bench::loadMono (juce::File (list[i].path), mono, rate, 30.0)) continue;
                double lr; auto low = af::downsample (mono.data(), (int) mono.size(), rate, lr);
                const auto k = af::detectKey (low, lr);
                const auto mt = af::classifyMaterial (low, lr, k);
                juce::String l; l << list[i].cat << "\t" << (int) mt.kind << "\t" << mt.hitShare << "\t" << mt.strongNotes << "\t" << k.tonality << "\t" << mt.onsetsPerSecond << "\t" << mt.seconds << "\t" << af::detectLoopHitPitch (low, lr).clarity << "\t" << list[i].path << "\t" << mt.hitShareAbove;
                const std::lock_guard<std::mutex> g (m); out.add (l);
            }
        };
        std::vector<std::thread> pool; for (int t = 0; t < 12; ++t) pool.emplace_back (work); for (auto& t : pool) t.join();
        juce::File (juce::String (argv[3])).replaceWithText (out.joinIntoString ("\n") + "\n");
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "hits")
    {
        std::vector<bench::HitVariant> v;
        auto add = [&] (const char* n, double skip, int harm, double body, float flat = 0.0f) { af::HitOptions o; o.skipMs = skip; o.harmonics = harm; o.maxBodyMs = body; o.flatten = flat; v.push_back ({ n, o }); };
        add ("default", af::HitOptions().skipMs, af::HitOptions().harmonics, af::HitOptions().maxBodyMs, af::HitOptions().flatten);
        { af::HitOptions o; o.maxHz = 500; v.push_back ({ "max 500 Hz", o }); }
        { af::HitOptions o; o.maxHz = 700; v.push_back ({ "max 700 Hz", o }); }
        { af::HitOptions o; o.maxHz = 350; v.push_back ({ "max 350 Hz", o }); }
        add ("flatten 0.5", 30, 6, 900, 0.5f); add ("flatten 1", 30, 6, 900, 1.0f); add ("flatten 0.5 skip 50", 50, 6, 900, 0.5f);
        add ("flatten 0.5 body 1500", 30, 6, 1500, 0.5f); add ("flatten 0.7 3 harm", 30, 3, 900, 0.7f);
        add ("skip 10 ms", 10, 6, 900); add ("skip 60 ms", 60, 6, 900); add ("skip 100 ms", 100, 6, 900);
        add ("1 harmonic", 30, 1, 900); add ("3 harmonics", 30, 3, 900); add ("body 300 ms", 30, 6, 300);
        const auto md = bench::runHits (juce::File (juce::String (argv[2])), v, juce::File (juce::String (argv[3])));
        std::printf ("%s\n", md.toRawUTF8());
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "peaks")
    {
        // peaks list.tsv out.bin [maxSeconds]: per file: path, rate, hop, frames of (energy, n, n x (freq, mag)) as float32
        auto list = bench::readList (juce::File (juce::String (argv[2])));
        const double maxSecs = argc > 4 ? juce::String (argv[4]).getDoubleValue() : 60.0;
        std::vector<juce::MemoryBlock> blocks (list.size());
        std::atomic<size_t> next { 0 };
        auto work = [&]
        {
            for (size_t i; (i = next++) < list.size();)
            {
                std::vector<float> mono; double rate;
                juce::MemoryOutputStream os (blocks[i], false);
                if (! bench::loadMono (juce::File (list[i].path), mono, rate, maxSecs)) { os.writeInt (-1); continue; }
                double lr; auto low = af::downsample (mono.data(), (int) mono.size(), rate, lr);
                std::vector<std::vector<std::pair<float, float>>> fr; std::vector<float> en; double hop;
                af::keyFramePeaks (low, lr, fr, en, hop);
                os.writeInt ((int) i); os.writeFloat ((float) lr); os.writeFloat ((float) hop); os.writeFloat ((float) ((double) mono.size() / rate)); os.writeInt ((int) fr.size());
                for (size_t f = 0; f < fr.size(); ++f)
                {
                    os.writeFloat (en[f]); os.writeInt ((int) fr[f].size());
                    for (auto& p : fr[f]) { os.writeFloat (p.first); os.writeFloat (p.second); }
                }
            }
        };
        std::vector<std::thread> pool; for (int t = 0; t < 12; ++t) pool.emplace_back (work); for (auto& t : pool) t.join();
        juce::FileOutputStream fo { juce::File (juce::String (argv[3])) }; fo.setPosition (0); fo.truncate();
        for (auto& b : blocks) fo.write (b.getData(), b.getSize());
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "frames")
    {
        // frames list.tsv out.bin [maxSeconds]: per file: index, T, T x 27 model inputs, 24 scores, root, minor (float32 / int32)
        auto list = bench::readList (juce::File (juce::String (argv[2])));
        const double maxSecs = argc > 4 ? juce::String (argv[4]).getDoubleValue() : 60.0;
        std::vector<juce::MemoryBlock> blocks (list.size());
        std::atomic<size_t> next { 0 };
        auto work = [&]
        {
            for (size_t i; (i = next++) < list.size();)
            {
                std::vector<float> mono; double rate;
                juce::MemoryOutputStream os (blocks[i], false);
                if (list[i].root < 0 || ! bench::loadMono (juce::File (list[i].path), mono, rate, maxSecs)) continue;
                double lr; auto low = af::downsample (mono.data(), (int) mono.size(), rate, lr);
                std::vector<af::KeyFrame> fr; af::KeyOptions o; o.frameDump = &fr;
                const auto k = af::detectKey (low, lr, o);
                os.writeInt ((int) i); os.writeInt ((int) fr.size());
                for (auto& row : fr) for (float v : row) os.writeFloat (v);
                for (float v : k.scores) os.writeFloat (v);
                os.writeInt (k.root); os.writeInt (k.minor ? 1 : 0);
            }
        };
        std::vector<std::thread> pool; for (int t = 0; t < 12; ++t) pool.emplace_back (work); for (auto& t : pool) t.join();
        juce::FileOutputStream fo { juce::File (juce::String (argv[3])) }; fo.setPosition (0); fo.truncate();
        for (auto& b : blocks) fo.write (b.getData(), b.getSize());
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "chroma")
    {
        // chroma list.tsv out.tsv : path root minor cat full[12] bass[12]
        auto list = bench::readList (juce::File (juce::String (argv[2])));
        juce::StringArray out; std::mutex m; std::atomic<size_t> next { 0 };
        auto work = [&]
        {
            for (size_t i; (i = next++) < list.size();)
            {
                const auto& e = list[i];
                if (e.root < 0 || e.minor < 0) continue;
                std::vector<float> mono; double rate;
                if (! bench::loadMono (juce::File (e.path), mono, rate)) continue;
                double lr; auto low = af::downsample (mono.data(), (int) mono.size(), rate, lr);
                auto k = af::detectKey (low, lr);
                juce::String l; l << e.path << "\t" << e.root << "\t" << e.minor << "\t" << e.cat;
                for (float v : k.full) l << "\t" << juce::String (v, 4);
                for (float v : k.bass) l << "\t" << juce::String (v, 4);
                for (float v : k.start) l << "\t" << juce::String (v, 4);
                for (float v : k.end) l << "\t" << juce::String (v, 4);
                for (float v : k.lowest) l << "\t" << juce::String (v, 4);
                for (float v : k.chords) l << "\t" << juce::String (v, 4);
                for (float v : k.roots) l << "\t" << juce::String (v, 4);
                l << "\t" << juce::String ((double) mono.size() / rate, 2);
                for (float v : k.salience) l << "\t" << juce::String (v, 6);
                for (float v : k.roots) l << "\t" << juce::String (v, 6);   // full precision for the model check
                for (float v : k.scores) l << "\t" << juce::String (v, 6);
                l << "\t" << k.root << "\t" << (int) k.minor << "\t" << k.altRoot << "\t" << (int) k.altMinor;
                const std::lock_guard<std::mutex> g (m); out.add (l);
            }
        };
        std::vector<std::thread> pool; for (int t = 0; t < 12; ++t) pool.emplace_back (work); for (auto& t : pool) t.join();
        juce::File (juce::String (argv[3])).replaceWithText (out.joinIntoString ("\n") + "\n");
        return 0;
    }
    if (argc < 3) { std::printf ("usage: AutoFindBench list.tsv outdir [sweep|final] [limit]\n"); return 2; }
    auto list = bench::readList (juce::File (juce::String (argv[1])));
    const juce::File out { juce::String (argv[2]) };
    out.createDirectory();
    const juce::String mode = argc > 3 ? juce::String (argv[3]) : "final";
    if (argc > 4) list.resize (std::min (list.size(), (size_t) juce::String (argv[4]).getIntValue()));
    std::vector<bench::KeyVariant> kv; std::vector<bench::TempoVariant> tv;
    if (mode == "sweep") { kv = sweepKeyVariants(); tv = sweepTempoVariants(); }
    if (mode == "tempo") { tv = sweepTempoVariants(); kv.clear(); }
    else
    {
        kv.push_back ({ "AutoFind 1.2.1 (audio only)", af::KeyOptions() });
        { af::KeyOptions o; o.profile = af::profLoopsV1; kv.push_back ({ "AutoFind 1.0.0 linear model (audio only, on the fixed chroma)", o }); }
        { af::KeyOptions o; o.profile = af::profEdma; kv.push_back ({ "baseline: same chroma + EDMA profile (Faraldo / Essentia)", o }); }
        { af::KeyOptions o; o.profile = af::profTemperley; kv.push_back ({ "baseline: same chroma + Temperley profile", o }); }
        { af::KeyOptions o; o.profile = af::profKrumhansl; kv.push_back ({ "baseline: same chroma + Krumhansl profile", o }); }
        kv.push_back ({ "AutoFind 1.2.1 + key in the file name (drop mode)", af::KeyOptions(), true });
        tv.push_back ({ "audio only", af::TempoOptions(), false, false });
        tv.push_back ({ "audio + loop length", af::TempoOptions(), true, false });
        tv.push_back ({ "audio + loop length + file name", af::TempoOptions(), true, true });
        if (mode == "audio") tv = { { "audio only", af::TempoOptions(), false, false } };
    }
    const auto md = bench::run (list, kv, tv, out.getChildFile ("benchmark-files.tsv"));
    out.getChildFile ("benchmark-" + mode + ".md").replaceWithText (md);
    std::printf ("%s\n", md.toRawUTF8());
    return 0;
}

std::vector<bench::KeyVariant> sweepKeyVariants()
{
    std::vector<bench::KeyVariant> v;
    for (int p = 0; p < af::numProfiles; ++p)
    {
        af::KeyOptions o; o.profile = p;
        v.push_back ({ juce::String ("profile ") + af::profileName (p), o });
    }
    { af::KeyOptions o; o.bassWeight = 0.0f; v.push_back ({ "mix, no bass chroma", o }); }
    { af::KeyOptions o; o.bassWeight = 1.0f; v.push_back ({ "mix, bass 1.0", o }); }
    { af::KeyOptions o; o.harmonics = 4; v.push_back ({ "mix, 4 harmonics", o }); }
    { af::KeyOptions o; o.tuning = false; v.push_back ({ "mix, no tuning", o }); }
    { af::KeyOptions o; o.compress = false; v.push_back ({ "mix, linear mags", o }); }
    { af::KeyOptions o; o.maxHz = 2000.0f; v.push_back ({ "mix, max 2 kHz", o }); }
    { af::KeyOptions o; o.harmonicCut = 1.0f; v.push_back ({ "mix, no harmonic cut", o }); }
    { af::KeyOptions o; o.harmonicCut = 0.0f; v.push_back ({ "mix, harmonic cut 0", o }); }
    { af::KeyOptions o; o.harmonicCut = 0.3f; v.push_back ({ "mix, harmonic cut 0.3", o }); }
    { af::KeyOptions o; o.harmonicRatio = 0.02f; v.push_back ({ "mix, harmonic ratio 0.02", o }); }
    { af::KeyOptions o; o.harmonicRatio = 0.5f; v.push_back ({ "mix, harmonic ratio 0.5", o }); }
    return v;
}

std::vector<bench::TempoVariant> sweepTempoVariants()
{
    std::vector<bench::TempoVariant> v;
    v.push_back ({ "audio only", af::TempoOptions(), false, false });
    { af::TempoOptions o; o.priorOctaves = 0.5; v.push_back ({ "audio, narrow prior", o, false, false }); }
    { af::TempoOptions o; o.priorOctaves = 1.5; v.push_back ({ "audio, wide prior", o, false, false }); }
    { af::TempoOptions o; o.priorCentre = 128; v.push_back ({ "audio, prior 128", o, false, false }); }
    auto w = [&] (const char* name, std::array<float, 4> b, float h, double oct = 0.85, double c = 120.0)
    { af::TempoOptions o; for (int i = 0; i < 4; ++i) o.beatW[i] = b[(size_t) i]; o.halfW = h; o.priorOctaves = oct; o.priorCentre = c; v.push_back ({ name, o, false, false }); };
    w ("B 1 .5 .2 .3 h.5", { 1, 0.5f, 0.2f, 0.3f }, 0.5f);
    w ("C beat only h.5", { 1, 0, 0, 0 }, 0.5f);
    w ("D 1 .8 .5 .8 h0", { 1, 0.8f, 0.5f, 0.8f }, 0.0f);
    w ("E cur oct.6 c125", { 1, 0.6f, 0.35f, 0.5f }, 0.25f, 0.6, 125.0);
    w ("F 1 .3 0 .3 h.6 oct.6 c125", { 1, 0.3f, 0, 0.3f }, 0.6f, 0.6, 125.0);
    w ("G 1 .5 .2 .3 h.5 oct.6 c122", { 1, 0.5f, 0.2f, 0.3f }, 0.5f, 0.6, 122.0);
    w ("H 1 .4 0 .4 h.8 oct.7 c120", { 1, 0.4f, 0.0f, 0.4f }, 0.8f, 0.7, 120.0);
    v.push_back ({ "audio + loop length", af::TempoOptions(), true, false });
    v.push_back ({ "audio + loop + file name", af::TempoOptions(), true, true });
    return v;
}
