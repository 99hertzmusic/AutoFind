#pragma once
// AutoFind: key names, Camelot codes and THE SHIFT MATHS (how many semitones move a track into the song key).
// Header-only, no state: the processor, the editor, the benchmark and the tests all use it.
#include <juce_core/juce_core.h>
#include <vector>

namespace keymath
{
inline int wrap12 (int v) { return ((v % 12) + 12) % 12; }

// Names as producers write them: majors with flats (D♭, E♭, A♭, B♭), minors with sharps where that's usual (C♯m, G♯m).
inline juce::String noteName (int root, bool minor)
{
    static const char* maj[] = { "C", "D\xe2\x99\xad", "D", "E\xe2\x99\xad", "E", "F", "F\xe2\x99\xaf", "G", "A\xe2\x99\xad", "A", "B\xe2\x99\xad", "B" };
    static const char* min[] = { "C", "C\xe2\x99\xaf", "D", "E\xe2\x99\xad", "E", "F", "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "B\xe2\x99\xad", "B" };
    return juce::String::fromUTF8 ((minor ? min : maj)[wrap12 (root)]);
}
// "F MINOR", "A♭ MAJOR" ("--" when not found)
inline juce::String keyName (int root, bool minor)
{
    if (root < 0) return "--";
    return noteName (root, minor) + (minor ? " MINOR" : " MAJOR");
}
// "Fm", "A♭"
inline juce::String shortKeyName (int root, bool minor)
{
    if (root < 0) return "--";
    return noteName (root, minor) + (minor ? "m" : "");
}
// ASCII for file names: "Fm", "Ab", "C#m"
inline juce::String fileKeyName (int root, bool minor)
{
    static const char* maj[] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char* min[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B" };
    return juce::String ((minor ? min : maj)[wrap12 (root)]) + (minor ? "m" : "");
}
// Camelot wheel code: Am = 8A, C = 8B; one step round the wheel = a fifth.
inline juce::String camelot (int root, bool minor)
{
    if (root < 0) return {};
    const int k = wrap12 (7 * (root - (minor ? 9 : 0)));
    return juce::String ((7 + k) % 12 + 1) + (minor ? "A" : "B");
}

// How a found key relates to the true one (benchmark + display).
enum Relation { same = 0, relative, fifth, parallel, other };
inline Relation relation (int root, bool minor, int trueRoot, bool trueMinor)
{
    if (root < 0 || trueRoot < 0) return other;
    if (root == trueRoot && minor == trueMinor) return same;
    if (minor != trueMinor && root == wrap12 (trueRoot + (trueMinor ? 3 : 9))) return relative;
    if (minor == trueMinor && (wrap12 (root - trueRoot) == 7 || wrap12 (root - trueRoot) == 5)) return fifth;
    if (root == trueRoot) return parallel;
    return other;
}
inline const char* relationName (Relation r)
{
    static const char* n[] = { "same", "relative", "fifth", "parallel", "other" };
    return n[(int) r];
}

// The smallest move from one note to another: -6..+5 semitones (a tritone goes down: less artefacts than up).
inline int smallestMove (int from, int to)
{
    int d = wrap12 (to - from);
    if (d >= 6) d -= 12;
    return d;
}

// The relative key of a key (A minor <-> C major).
inline int relativeRoot (int root, bool minor) { return wrap12 (root + (minor ? 3 : 9)); }

struct ShiftPlan
{
    bool valid = false;
    int autoSemis = 0;          // what AutoFind picked (-6..+5)
    int total = 0;              // + the manual nudge, -12..+12
    bool relativeMatch = false; // the track is the song key's relative: no move needed
    int targetRoot = -1;        // the key the track ends up in
    bool targetMinor = false;
};

// track key -> song key.
// Same mode (minor + minor): move the root onto the song's root.
// Other mode (a minor loop in a major song): useRelative (default) moves it into the song's relative key, so it uses
// exactly the song's notes; off = onto the song's root note instead (parallel key). Either way, when the track is
// ALREADY the song's relative (F minor in A♭ major), it's a match: no shift.
inline ShiftPlan plan (int trackRoot, bool trackMinor, int songRoot, bool songMinor, bool useRelative, int nudge)
{
    ShiftPlan p;
    if (trackRoot < 0 || songRoot < 0) return p;
    p.valid = true;
    int target = songRoot;
    if (trackMinor != songMinor)
    {
        const int rel = relativeRoot (songRoot, songMinor);   // the song's relative, in the track's mode
        if (rel == wrap12 (trackRoot)) { target = rel; p.relativeMatch = true; }
        else if (useRelative) target = rel;
    }
    p.autoSemis = smallestMove (trackRoot, target);
    p.total = juce::jlimit (-12, 12, p.autoSemis + nudge);
    p.targetRoot = wrap12 (trackRoot + p.total);
    p.targetMinor = trackMinor;
    return p;
}

// "+2 ST", "-5 ST", "0 ST"
inline juce::String semisText (int s) { return (s > 0 ? "+" : "") + juce::String (s) + " ST"; }

// One line for the screen: "F MINOR → A♭ MAJOR (relative, no shift)", "G MINOR → F MINOR (-2 ST)"
inline juce::String planText (int trackRoot, bool trackMinor, int songRoot, bool songMinor, const ShiftPlan& p)
{
    if (! p.valid) return {};
    const auto arrow = juce::String::fromUTF8 (" \xe2\x86\x92 ");
    auto s = keyName (trackRoot, trackMinor) + arrow + keyName (songRoot, songMinor);
    if (p.total == 0) s << (p.relativeMatch ? " (RELATIVE, NO SHIFT)" : " (SAME KEY, NO SHIFT)");
    else s << " (" << semisText (p.total) << ")";
    return s;
}

// ── Hits (drums, one-shots): snap the hit's note to the nearest good note of the song key ─────────────────
// Good notes = the major triad of the key's pair + its relative minor root: in A♭ major (or F minor) A♭ C E♭ F.
// looser = any note of the scale. The move is the smallest (-6..+6); a tie goes down.
inline std::vector<int> hitTargets (int songRoot, bool songMinor, bool looser)
{
    const int M = wrap12 (songMinor ? songRoot + 3 : songRoot);
    if (looser) return { M, wrap12 (M + 2), wrap12 (M + 4), wrap12 (M + 5), wrap12 (M + 7), wrap12 (M + 9), wrap12 (M + 11) };
    return { M, wrap12 (M + 4), wrap12 (M + 7), wrap12 (M + 9) };
}
inline int snapMove (int hitPc, const std::vector<int>& targets)
{
    int best = 99;
    for (int t : targets)
        for (int d : { wrap12 (t - hitPc), wrap12 (t - hitPc) - 12 })
            if (std::abs (d) < std::abs (best) || (std::abs (d) == std::abs (best) && d < best)) best = d;
    return best == 99 ? 0 : best;
}
inline ShiftPlan planHit (int hitPc, int songRoot, bool songMinor, bool looser, int nudge)
{
    ShiftPlan p;
    if (hitPc < 0 || songRoot < 0) return p;
    p.valid = true;
    p.autoSemis = snapMove (wrap12 (hitPc), hitTargets (songRoot, songMinor, looser));
    p.total = juce::jlimit (-12, 12, p.autoSemis + nudge);
    p.targetRoot = wrap12 (hitPc + p.total);
    return p;
}
// A note spelled the way the song key writes it (A♭ major: A♭ C E♭ F; E major: G♯ ...).
inline juce::String noteInKey (int pc, int songRoot, bool songMinor)
{
    const int M = wrap12 (songMinor ? songRoot + 3 : songRoot);
    const bool flats = M == 5 || M == 10 || M == 3 || M == 8 || M == 1;   // F B♭ E♭ A♭ D♭ (and their relative minors)
    static const char* flat[]  = { "C", "D\xe2\x99\xad", "D", "E\xe2\x99\xad", "E", "F", "G\xe2\x99\xad", "G", "A\xe2\x99\xad", "A", "B\xe2\x99\xad", "B" };
    static const char* sharp[] = { "C", "C\xe2\x99\xaf", "D", "D\xe2\x99\xaf", "E", "F", "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "A\xe2\x99\xaf", "B" };
    return juce::String::fromUTF8 ((flats ? flat : sharp)[wrap12 (pc)]);
}
// "CLAP AT C♯ → C (−1 ST)": the hit's own note in sharps (as producers say it), the target in the song key's spelling.
inline juce::String hitPlanText (const juce::String& what, int hitPc, const ShiftPlan& p, int songRoot = -1, bool songMinor = false)
{
    if (! p.valid) return {};
    const auto arrow = juce::String::fromUTF8 (" \xe2\x86\x92 ");
    auto s = what + " AT " + noteName (hitPc, true) + arrow + (songRoot >= 0 ? noteInKey (p.targetRoot, songRoot, songMinor) : noteName (p.targetRoot, true));
    s << (p.total == 0 ? " (IN KEY, NO SHIFT)" : " (" + semisText (p.total) + ")");
    return s;
}
} // namespace keymath
