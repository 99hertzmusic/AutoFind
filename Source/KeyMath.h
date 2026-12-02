#pragma once
// AutoFind: key names, Camelot codes and THE SHIFT MATHS (how many semitones move a track into the song key).
// Header-only, no state: the processor, the editor, the benchmark and the tests all use it.
#include <juce_core/juce_core.h>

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
} // namespace keymath
