#pragma once
// AutoFind: limits, file locations and THE FREE / UPGRADE SPLIT.
// Everything about what is free and what needs the upgrade lives in this file. To move a feature, flip its flag
// below: the processor (audio), the editor (padlocks) and the tests all read it.
//
// Parameter order is saved in sessions and automation: never reorder or insert, only append.

namespace afind
{
inline constexpr double learnSeconds     = 20.0;   // seconds of real (non-silent) audio LEARN listens to
inline constexpr double maxSampleSeconds = 60.0;   // dropped samples are trimmed to this
inline constexpr float  silenceDb        = -55.0f; // quieter than this isn't "the track playing"
inline constexpr int    maxNudge         = 12;     // manual +- semitones on top of the automatic shift
inline constexpr float  safePeak         = 0.8912509f;   // -1 dBFS: rendered samples (playback + export) never peak above it

// ── THE FREE / UPGRADE SPLIT ──────────────────────────────────────────────────
// true = needs the upgrade (licence key or 7-day trial). false = free.
// Always free: LEARN on a track (key + tempo + how sure), the song key picker, the shift AutoFind works out
// (shown, not applied), RELATIVE + NUDGE (they change the shown shift), dropping a sample to read its key + tempo.
namespace gate
{
    inline constexpr bool upgradeLiveShift  = true;   // the track is actually pitch-shifted into the song key
    inline constexpr bool upgradeSamplePlay = true;   // a dropped sample plays in the song key + tempo
    inline constexpr bool upgradeExport     = true;   // DRAG WAV OUT / SAVE WAV
    inline constexpr bool upgradeSongLearn  = true;   // LEARN SONG KEY from the side chain

    inline bool liveShiftAllowed (bool up)  { return up || ! upgradeLiveShift; }
    inline bool samplePlayAllowed (bool up) { return up || ! upgradeSamplePlay; }
    inline bool exportAllowed (bool up)     { return up || ! upgradeExport; }
    inline bool songLearnAllowed (bool up)  { return up || ! upgradeSongLearn; }
}

inline constexpr const char* licenceProduct = "autofind";   // NOT on the server's product allowlist yet
inline constexpr const char* buyUrl = "https://99hertz.com/autofind?utm_source=plugin&utm_medium=autofind&utm_campaign=upgrade";
} // namespace afind
