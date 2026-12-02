// AutoFind: offline pitch + time rendering (see Render.h).
#include "Render.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <cmath>

namespace afrender
{
namespace
{
using Stretch = signalsmith::stretch::SignalsmithStretch<float>;

void configure (Stretch& s, int ch, double rate, float semis, bool formant)
{
    s.presetDefault (ch, (float) rate);
    // Tonality limit: above ~8 kHz partials are shifted as noise (keeps hats and air crisp instead of metallic).
    s.setTransposeSemitones (semis, (float) (8000.0 / rate));
    if (formant) { s.setFormantSemitones (0.0f, true); s.setFormantBase (0.0f); }
}
} // namespace

juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& in, double inRate, double outRate)
{
    if (std::abs (inRate - outRate) < 0.5 || in.getNumSamples() == 0) return in;
    const double ratio = inRate / outRate;
    const int n = (int) std::floor (in.getNumSamples() / ratio);
    juce::AudioBuffer<float> out (in.getNumChannels(), n);
    for (int c = 0; c < in.getNumChannels(); ++c)
    {
        juce::WindowedSincInterpolator interp;
        // Pad the end so the interpolator has samples to look ahead into.
        std::vector<float> padded ((size_t) in.getNumSamples() + 256, 0.0f);
        std::copy (in.getReadPointer (c), in.getReadPointer (c) + in.getNumSamples(), padded.begin());
        interp.process (ratio, padded.data(), out.getWritePointer (c), n);
    }
    return out;
}

int barsFor (double seconds, double bpm)
{
    const double bars = seconds * bpm / 240.0;
    int best = 1;
    for (int b : { 1, 2, 4, 8, 16, 32, 64 }) if (std::abs (std::log2 (bars / b)) < std::abs (std::log2 (bars / best))) best = b;
    // Not a power of two but clearly a whole number (3, 6, 12 bars): use it.
    const int whole = (int) std::lround (bars);
    if (whole >= 1 && std::abs (bars - whole) < 0.05 && std::abs (bars - best) > 0.05) best = whole;
    return best;
}

bool renderLoop (const juce::AudioBuffer<float>& src, const LoopSpec& spec, juce::AudioBuffer<float>& out)
{
    const int ch = juce::jmax (1, src.getNumChannels());
    const int inLen = (int) std::lround (spec.bars * 4.0 * 60.0 / spec.srcBpm * spec.rate);
    const int outLen = (int) std::lround (spec.bars * 4.0 * 60.0 / spec.hostBpm * spec.rate);
    if (inLen < 64 || outLen < 64 || src.getNumSamples() < 64) return false;

    // Exactly the loop (cut a tail off, or pad a short file with silence), three times back to back.
    juce::AudioBuffer<float> three (ch, inLen * 3);
    three.clear();
    for (int c = 0; c < ch; ++c)
        for (int k = 0; k < 3; ++k)
            three.copyFrom (c, k * inLen, src, juce::jmin (c, src.getNumChannels() - 1), 0, juce::jmin (inLen, src.getNumSamples()));

    juce::AudioBuffer<float> outThree (ch, outLen * 3);
    Stretch s (99);
    configure (s, ch, spec.rate, spec.semis, spec.formant);
    s.exact (three.getArrayOfReadPointers(), inLen * 3, outThree.getArrayOfWritePointers(), outLen * 3);

    out.setSize (ch, outLen, false, false, true);
    for (int c = 0; c < ch; ++c) out.copyFrom (c, 0, outThree, c, outLen, outLen);
    return true;
}

void renderOneShot (const juce::AudioBuffer<float>& src, double rate, float semis, double timeRatio, bool formant,
                    juce::AudioBuffer<float>& out)
{
    const int ch = juce::jmax (1, src.getNumChannels());
    const int outLen = (int) std::lround (src.getNumSamples() * timeRatio);
    out.setSize (ch, outLen, false, true, true);
    Stretch s (99);
    configure (s, ch, rate, semis, formant);
    if (! s.exact (src.getArrayOfReadPointers(), src.getNumSamples(), out.getArrayOfWritePointers(), outLen))
        out.clear();
}
} // namespace afrender
