#pragma once
// AutoFind: offline pitch + time rendering of dropped samples (Signalsmith Stretch), on a worker thread.
#include <juce_audio_basics/juce_audio_basics.h>

namespace afrender
{
struct LoopSpec
{
    double srcBpm = 120.0;     // the sample's own tempo
    int bars = 1;              // whole bars in the sample at that tempo
    double hostBpm = 120.0;    // the song tempo it should play at
    double rate = 44100.0;     // output sample rate (the session's)
    float semis = 0.0f;        // pitch shift
    bool formant = false;      // keep a voice's character (formants) when shifting
};

// Resample to `outRate` (windowed sinc). Returns the input unchanged when the rates match.
juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& in, double inRate, double outRate);

// One seamless loop: `src` (already at spec.rate) trimmed / padded to its bars, shifted and stretched to the host
// tempo. Processed as three copies back to back and the middle one kept, so the end flows into the start.
// Length = bars * 4 beats at hostBpm. Returns false if the source is too short.
bool renderLoop (const juce::AudioBuffer<float>& src, const LoopSpec& spec, juce::AudioBuffer<float>& out);

// Not a loop: shift by `semis` and stretch by `timeRatio` (output length / input length) in one go.
void renderOneShot (const juce::AudioBuffer<float>& src, double rate, float semis, double timeRatio, bool formant,
                    juce::AudioBuffer<float>& out);

// Whole bars a sample of this length is at this tempo (1, 2, 4, 8, 16 ... closest; at least 1).
int barsFor (double seconds, double bpm);
} // namespace afrender
