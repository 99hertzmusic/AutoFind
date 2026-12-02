// AutoFind – processor: LEARN capture + analysis, live pitch shift, dropped-sample playback, state.
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <cmath>

// ── Live pitch shifter (Signalsmith Stretch, default preset: 120 ms blocks, 30 ms hops) ──
struct AutoFindAudioProcessor::LiveShifter
{
    signalsmith::stretch::SignalsmithStretch<float> s { 1234 };
    void configure (int ch, double rate)
    {
        s.presetDefault (ch, (float) rate);
        s.reset();   // sizes the stashed buffers once here, so later resets on the audio thread don't allocate
    }
    void set (float semis, bool voice, double rate)
    {
        s.setTransposeSemitones (semis, (float) (8000.0 / rate));
        s.setFormantSemitones (0.0f, voice);
    }
    int latency() const { return s.inputLatency() + s.outputLatency(); }
    int interval() const { return s.intervalSamples(); }
};

class AutoFindWorker : public juce::Thread
{
public:
    explicit AutoFindWorker (AutoFindAudioProcessor& p) : juce::Thread ("AutoFind worker"), proc (p) {}
    void run() override
    {
        while (! threadShouldExit())
        {
            proc.workerTick();
            wait (40);
        }
    }
private:
    AutoFindAudioProcessor& proc;
};

static const juce::StringArray noteChoices { "C", "C#/Db", "D", "D#/Eb", "E", "F", "F#/Gb", "G", "G#/Ab", "A", "A#/Bb", "B" };

AutoFindAudioProcessor::AutoFindAudioProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                       .withInput ("Side Chain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "AutoFindState", createParameterLayout())
{
    pSongRoot = apvts.getRawParameterValue ("songRoot");
    pSongMode = apvts.getRawParameterValue ("songMode");
    pShift    = apvts.getRawParameterValue ("shift");
    pNudge    = apvts.getRawParameterValue ("nudge");
    pRelative = apvts.getRawParameterValue ("relative");
    pVoice    = apvts.getRawParameterValue ("voice");
    pPlay     = apvts.getRawParameterValue ("play");
    pAnyNote  = apvts.getRawParameterValue ("anyNote");
    apvts.addParameterListener ("songRoot", this);
    apvts.addParameterListener ("songMode", this);

    shifter = std::make_unique<LiveShifter>();
    setLicenceInfo (licence.check());
    licenceWatcher = std::make_unique<hz::LicenceWatcher> (licence, licenceInfo, [this] (const hz::LicenceInfo& i) { setLicenceInfo (i); });

    prepareToPlay (44100.0, 512);   // so tests / hosts that ask for latency first get the real number
    learning[trackTarget] = true;   // learn the track as soon as it plays
    worker = std::make_unique<AutoFindWorker> (*this);
    worker->startThread (juce::Thread::Priority::low);
    startTimerHz (10);
}

AutoFindAudioProcessor::~AutoFindAudioProcessor()
{
    stopTimer();
    if (worker != nullptr) worker->stopThread (4000);
    apvts.removeParameterListener ("songRoot", this);
    apvts.removeParameterListener ("songMode", this);
}

juce::AudioProcessorValueTreeState::ParameterLayout AutoFindAudioProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    // Order is saved in sessions: only append.
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "songRoot", 1 }, "Song Key", noteChoices, 9));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "songMode", 1 }, "Song Scale", StringArray { "Major", "Minor" }, 1));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "shift", 1 }, "Live Shift", true));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "nudge", 1 }, "Nudge", -afind::maxNudge, afind::maxNudge, 0,
                                                AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return keymath::semisText (v); })));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "relative", 1 }, "Shift To Relative", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "voice", 1 }, "Natural Voice", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "play", 1 }, "Play Sample", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "anyNote", 1 }, "Hits Snap To Any Scale Note", false));   // 1.1
    return l;
}

void AutoFindAudioProcessor::parameterChanged (const juce::String& id, float)
{
    if (! settingState && (id == "songRoot" || id == "songMode")) songSet = true;   // picked here or automated by the host
}

bool AutoFindAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (layouts.getMainInputChannelSet() != out) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}

bool AutoFindAudioProcessor::sidechainConnected() const
{
    auto* b = getBus (true, 1);
    return b != nullptr && b->isEnabled() && b->getNumberOfChannels() > 0;
}

// ── Prepare ──────────────────────────────────────────────────────────────────
void AutoFindAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate > 0 ? sampleRate : 44100.0;
    maxBlock = juce::jmax (16, samplesPerBlock);
    numCh = juce::jlimit (1, 2, getMainBusNumOutputChannels() > 0 ? getMainBusNumOutputChannels() : 2);

    shifter->configure (numCh, sr);
    latency = shifter->latency();
    setLatencySamples (latency);
    wet.setSize (numCh, maxBlock, false, true, false);
    dryLine.setSize (numCh, latency + 1, false, true, false);
    dryLine.clear(); dryWrite = 0;
    stretchRunning = false; primed = 0; mix = 0.0f; lastSemis = 1000.0f;
    mixStep = (float) (1.0 / (0.03 * sr));

    decim = juce::jmax (1, (int) std::lround (sr / 11025.0));
    lowRate = sr / decim;
    for (auto& c : capture)
    {
        const int want = (int) (afind::learnSeconds * lowRate) + 16;
        if ((int) c.buf.size() != want) { c.buf.assign ((size_t) want, 0.0f); c.reset = true; }
        const auto co = juce::IIRCoefficients::makeLowPass (sr, juce::jmin (4500.0, 0.42 * lowRate));
        c.lp1.setCoefficients (co); c.lp2.setCoefficients (co);
        c.lp1.reset(); c.lp2.reset(); c.phase = 0;
    }
    playGain = 0.0f;
    const juce::ScopedLock sl (garbageLock);
}

void AutoFindAudioProcessor::reset()
{
    dryLine.clear();
    stretchRunning = false; primed = 0; mix = 0.0f;
}

// ── Audio ────────────────────────────────────────────────────────────────────
void AutoFindAudioProcessor::captureBlock (int t, const juce::AudioBuffer<float>& buf, int firstCh, int chans, int n)
{
    auto& c = capture[(size_t) t];
    if (c.reset.exchange (false)) { c.pos = 0; c.phase = 0; c.lp1.reset(); c.lp2.reset(); heard[(size_t) t] = false; }
    if (! learning[(size_t) t].load() || chans <= 0) return;
    float peak = 0.0f;
    for (int ch = 0; ch < chans; ++ch) peak = juce::jmax (peak, buf.getMagnitude (firstCh + ch, 0, n));
    if (juce::Decibels::gainToDecibels (peak, -200.0f) < afind::silenceDb) return;   // only real audio counts
    heard[(size_t) t] = true;
    int pos = c.pos.load();
    const int cap = (int) c.buf.size();
    const float g = 1.0f / (float) chans;
    for (int i = 0; i < n && pos < cap; ++i)
    {
        float x = 0.0f;
        for (int ch = 0; ch < chans; ++ch) x += buf.getSample (firstCh + ch, i);
        x = c.lp2.processSingleSampleRaw (c.lp1.processSingleSampleRaw (x * g));
        if (++c.phase >= decim) { c.phase = 0; c.buf[(size_t) pos++] = x; }
    }
    c.pos.store (pos);
}

AutoFindAudioProcessor::Effective AutoFindAudioProcessor::resolve() const
{
    Effective e;
    const int tr = trackRootA.load();
    if (songSet.load())
    {
        if (trackHitA.load())
            e.plan = keymath::planHit (tr, juce::roundToInt (pSongRoot->load()), pSongMode->load() > 0.5f,
                                       pAnyNote->load() > 0.5f, juce::roundToInt (pNudge->load()));
        else
            e.plan = keymath::plan (tr, trackMinorA.load(), juce::roundToInt (pSongRoot->load()), pSongMode->load() > 0.5f,
                                    pRelative->load() > 0.5f, juce::roundToInt (pNudge->load()));
    }
    e.liveAllowed = afind::gate::liveShiftAllowed (upgraded.load());
    e.samplePlaying = afind::gate::samplePlayAllowed (upgraded.load()) && pPlay->load() > 0.5f && audioLoop != nullptr && ! audioLoop->oneShot;
    e.shifting = e.liveAllowed && pShift->load() > 0.5f && e.plan.valid && e.plan.total != 0 && ! e.samplePlaying;
    return e;
}

void AutoFindAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int mainIn = getMainBusNumInputChannels();
    const int chans = juce::jmin (numCh, buffer.getNumChannels(), getMainBusNumOutputChannels());
    if (n <= 0 || chans <= 0) return;

    // Transport
    double bpm = 0.0, ppq = 0.0; bool playing = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto p = pos->getPpqPosition()) ppq = *p;
            playing = pos->getIsPlaying();
        }
    uiHostBpm.store (bpm); uiPpq.store (ppq); uiPlaying.store (playing);

    // LEARN capture: the track (main input) and the song (side chain)
    captureBlock (trackTarget, buffer, 0, juce::jmin (mainIn, chans), n);
    if (sidechainConnected())
    {
        const int scFirst = getChannelIndexInProcessBlockBuffer (true, 1, 0);
        const int scCh = juce::jmin (getBus (true, 1)->getNumberOfChannels(), buffer.getNumChannels() - scFirst);
        captureBlock (songTarget, buffer, scFirst, scCh, n);
    }
    else captureBlock (songTarget, buffer, 0, 0, n);

    float inPk = 0.0f;
    for (int c = 0; c < chans; ++c) inPk = juce::jmax (inPk, buffer.getMagnitude (c, 0, n));
    uiInPeak.store (juce::jmax (inPk, uiInPeak.load() * 0.9f));

    // Pick up a newly rendered loop (never waits for the lock).
    {
        const juce::SpinLock::ScopedTryLockType tl (loopLock);
        if (tl.isLocked() && audioLoop != loop) audioLoop = loop;
    }

    const auto e = resolve();
    const int L = latency;
    const int dl = dryLine.getNumSamples();

    if (e.samplePlaying)
    {
        // ── A dropped sample plays in the song key + tempo, locked to the host bars, in place of the input ──
        const Loop& lp = *audioLoop;
        const int len = lp.audio.getNumSamples();
        const double loopBeats = lp.beats;
        const bool run = playing && bpm > 0.0 && len > 0;
        const float gStep = (float) (1.0 / (0.005 * sr));
        // keep the dry delay line moving (so switching back is seamless)
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < chans; ++c) dryLine.setSample (c, dryWrite, buffer.getSample (c, i));
            dryWrite = (dryWrite + 1) % dl;
        }
        const double beatsPerSample = bpm / 60.0 / sr;
        float lastPos = -1.0f;
        for (int i = 0; i < n; ++i)
        {
            playGain = run ? juce::jmin (1.0f, playGain + gStep) : juce::jmax (0.0f, playGain - gStep);
            float v[2] = { 0.0f, 0.0f };
            if (playGain > 0.0f && len > 0)
            {
                // We report `latency`: the host hears this output that much later, so play what belongs there.
                double beat = ppq + (i - L) * beatsPerSample;
                beat = std::fmod (beat, loopBeats); if (beat < 0) beat += loopBeats;
                const double idx = beat / loopBeats * len;
                const int i0 = juce::jlimit (0, len - 1, (int) idx);
                const int i1 = (i0 + 1) % len;
                const float f = (float) (idx - i0);
                for (int c = 0; c < chans; ++c)
                {
                    const int sc = juce::jmin (c, lp.audio.getNumChannels() - 1);
                    v[c] = (lp.audio.getSample (sc, i0) * (1.0f - f) + lp.audio.getSample (sc, i1) * f) * playGain;
                }
                lastPos = (float) (beat / loopBeats);
            }
            for (int c = 0; c < chans; ++c) buffer.setSample (c, i, v[c]);
        }
        uiLoopPos.store (run ? lastPos : -1.0f);
        stretchRunning = false; mix = 0.0f;
    }
    else
    {
        playGain = 0.0f;
        uiLoopPos.store (-1.0f);
        // ── Live shift: Signalsmith on the input, crossfaded against the same input delayed by the same latency ──
        const bool want = e.shifting;
        if (want && ! stretchRunning) { shifter->s.reset(); stretchRunning = true; primed = 0; lastSemis = 1000.0f; }
        const float semis = (float) e.plan.total;
        const bool voice = pVoice->load() > 0.5f;
        if (stretchRunning && (semis != lastSemis || voice != lastVoice) && e.plan.valid)
        {
            shifter->set (want ? semis : lastSemis, voice, sr);
            if (want) lastSemis = semis;
            lastVoice = voice;
        }
        for (int start = 0; start < n; start += maxBlock)
        {
            const int m = juce::jmin (maxBlock, n - start);
            if (stretchRunning)
            {
                for (int c = 0; c < chans; ++c) { inPtr[(size_t) c] = buffer.getWritePointer (c, start); outPtr[(size_t) c] = wet.getWritePointer (c); }
                shifter->s.process (inPtr.data(), m, outPtr.data(), m);
                primed += m;
            }
            const bool ready = stretchRunning && primed >= L + shifter->interval();
            const float target = want && ready ? 1.0f : 0.0f;
            for (int i = 0; i < m; ++i)
            {
                mix = mix < target ? juce::jmin (target, mix + mixStep) : juce::jmax (target, mix - mixStep);
                const int rd = (dryWrite + 1) % dl;   // oldest = `latency` samples ago
                for (int c = 0; c < chans; ++c)
                {
                    const float x = buffer.getSample (c, start + i);
                    const float dry = dryLine.getSample (c, rd);
                    dryLine.setSample (c, dryWrite, x);
                    const float w = stretchRunning ? wet.getSample (c, i) : 0.0f;
                    buffer.setSample (c, start + i, dry + (w - dry) * mix);
                }
                dryWrite = (dryWrite + 1) % dl;
            }
        }
        if (! want && mix <= 0.0f) stretchRunning = false;   // idle: no CPU when nothing is shifted
    }
    uiShiftMix.store (mix);

    for (int c = chans; c < buffer.getNumChannels(); ++c)
        if (c < getTotalNumOutputChannels()) buffer.clear (c, 0, n);
    float outPk = 0.0f;
    for (int c = 0; c < chans; ++c) outPk = juce::jmax (outPk, buffer.getMagnitude (c, 0, n));
    uiOutPeak.store (juce::jmax (outPk, uiOutPeak.load() * 0.9f));
}

// ── Found keys ───────────────────────────────────────────────────────────────
AutoFindAudioProcessor::Found AutoFindAudioProcessor::getFound (int t) const
{
    const juce::SpinLock::ScopedLockType l (foundLock);
    return found[(size_t) juce::jlimit (0, 1, t)];
}

void AutoFindAudioProcessor::setTrackKeyByHand (int root, bool minor)
{
    {
        const juce::SpinLock::ScopedLockType l (foundLock);
        auto& f = found[trackTarget];
        if (root < 0) { f = heardTrack; }
        else { f.root = keymath::wrap12 (root); f.minor = f.isHit ? false : minor; f.manual = true; }
        trackRootA = f.root; trackMinorA = f.minor; trackHitA = f.isHit;
    }
    if (root >= 0 && learning[trackTarget].load()) learning[trackTarget] = false;   // a key set by hand stops LEARN
}

void AutoFindAudioProcessor::setSongKey (int root, bool minor)
{
    auto set = [] (juce::RangedAudioParameter* p, float v) { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture(); };
    set (apvts.getParameter ("songRoot"), (float) keymath::wrap12 (root));
    set (apvts.getParameter ("songMode"), minor ? 1.0f : 0.0f);
    songSet = true;
}

void AutoFindAudioProcessor::setTrackFoundForTest (int root, bool minor, double bpm)
{
    const juce::SpinLock::ScopedLockType l (foundLock);
    Found f; f.root = root; f.minor = minor; f.bpm = bpm; f.confidence = 0.8f; f.tonality = 1.0f;
    found[trackTarget] = heardTrack = listening[trackTarget] = f;
    trackRootA = root; trackMinorA = minor; trackHitA = false;
    learning[trackTarget] = false;
}

// ── LEARN ────────────────────────────────────────────────────────────────────
void AutoFindAudioProcessor::requestLearn (int t)
{
    t = juce::jlimit (0, 1, t);
    if (learning[(size_t) t].load())
    {
        // Pressed again: stop and keep what it heard so far (if there's enough).
        analyseLearning (t, true);
        learning[(size_t) t] = false;
        return;
    }
    if (t == songTarget && ! afind::gate::songLearnAllowed (upgraded.load())) return;
    analysedPos[(size_t) t] = 0;
    progress[(size_t) t] = 0.0f;
    capture[(size_t) t].reset = true;
    capture[(size_t) t].pos = 0;
    learning[(size_t) t] = true;
}

void AutoFindAudioProcessor::analyseLearning (int t, bool final)
{
    auto& c = capture[(size_t) t];
    const int pos = juce::jmin (c.pos.load(), (int) c.buf.size());
    analysedPos[(size_t) t] = pos;
    progress[(size_t) t] = final ? 1.0f : (float) pos / (float) c.buf.size();
    if (pos < (int) (lowRate * 1.5)) return;   // not enough to say anything
    std::vector<float> x (c.buf.begin(), c.buf.begin() + pos);
    const auto k = af::detectKey (x, lowRate);
    af::TempoResult tr;
    if (t == trackTarget && pos > (int) (lowRate * 4.0))
    {
        af::TempoOptions to; to.hostBpm = uiHostBpm.load();
        tr = af::detectTempo (x, lowRate, to);
    }
    if (! k.valid()) return;
    Found f;
    f.root = k.root; f.minor = k.minor; f.confidence = k.confidence; f.tonality = k.tonality;
    f.chroma = k.chroma; f.prob = k.prob;
    f.altRoot = k.altRoot; f.altMinor = k.altMinor; f.pairSure = k.pairSure; f.altSure = k.altSure;
    if (t == trackTarget)
    {
        // Drums / hits get a NOTE (their pitch), tonal music a KEY. Decided from the audio.
        const auto mat = af::classifyMaterial (x, lowRate, k);
        f.why << "percussive " << juce::String (mat.percussive, 2) << ", notes " << mat.strongNotes << ", hits/s " << juce::String (mat.onsetsPerSecond, 2)
              << ", agreement " << juce::String (mat.hitAgreement, 2) << ", kind " << (int) mat.kind;
        if (mat.kind != af::Material::tonal)
        {
            const auto h = mat.kind == af::Material::oneShot ? af::detectHitPitch (x, lowRate) : af::detectLoopHitPitch (x, lowRate);
            if (h.valid())
            {
                f.isHit = true; f.hitMidi = h.midi; f.hitClarity = h.clarity;
                f.root = h.pitchClass(); f.minor = false; f.confidence = h.clarity; f.altRoot = -1;
            }
        }
    }
    f.bpm = tr.bpm; f.bpmConfidence = tr.confidence;
    const juce::SpinLock::ScopedLockType l (foundLock);
    if (t == trackTarget && f.bpm <= 0.0) f.bpm = listening[trackTarget].bpm;
    listening[(size_t) t] = f;          // the screen follows while it listens ...
    if (final)                          // ... the key (and so the shift) only changes when LEARN is done
    {
        if (t == trackTarget)
        {
            heardTrack = f;
            if (! found[trackTarget].manual) { found[trackTarget] = f; trackRootA = f.root; trackMinorA = f.minor; trackHitA = f.isHit; }
        }
        else { found[songTarget] = f; songLearnDone = true; }
    }
}

AutoFindAudioProcessor::Found AutoFindAudioProcessor::getListening (int t) const
{
    const juce::SpinLock::ScopedLockType l (foundLock);
    return listening[(size_t) juce::jlimit (0, 1, t)];
}

void AutoFindAudioProcessor::workerTick()
{
    for (int t = 0; t < 2; ++t)
    {
        if (! learning[(size_t) t].load()) continue;
        const auto& c = capture[(size_t) t];
        const int pos = c.pos.load();
        if (pos >= (int) c.buf.size()) { analyseLearning (t, true); learning[(size_t) t] = false; }   // done (flag last: the key is in first)
        else if (pos - analysedPos[(size_t) t] >= (int) lowRate) analyseLearning (t, false);
        else progress[(size_t) t] = (float) pos / (float) c.buf.size();
    }
    if (sampleDirty.exchange (false)) analyseSample();
    renderIfNeeded();
}

void AutoFindAudioProcessor::timerCallback()
{
    if (songLearnDone.exchange (false))
    {
        const auto f = getFound (songTarget);
        if (f.valid()) setSongKey (f.root, f.minor);
    }
    collectGarbage();
}

// ── Dropped samples ─────────────────────────────────────────────────────────
bool AutoFindAudioProcessor::loadSample (const juce::File& f, juce::String& error)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) { error = "CAN'T READ THAT FILE (WAV, AIFF, FLAC OR MP3)"; return false; }
    if (r->lengthInSamples < (juce::int64) (r->sampleRate * 0.25)) { error = "THAT FILE IS TOO SHORT"; return false; }
    const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (afind::maxSampleSeconds * r->sampleRate));
    juce::AudioBuffer<float> b ((int) juce::jlimit (1u, 2u, r->numChannels), n);
    r->read (&b, 0, n, 0, true, b.getNumChannels() > 1);
    return loadSampleAudio (std::move (b), r->sampleRate, f.getFileNameWithoutExtension(), f.getFullPathName(), error);
}

bool AutoFindAudioProcessor::loadSampleAudio (juce::AudioBuffer<float> audio, double rate, const juce::String& name,
                                              const juce::String& path, juce::String& error)
{
    if (audio.getNumSamples() < 16) { error = "THAT FILE IS EMPTY"; return false; }
    Sample::Ptr s = new Sample();
    s->name = name; s->path = path; s->audio = std::move (audio); s->rate = rate;
    s->seconds = s->audio.getNumSamples() / rate;
    {
        const juce::SpinLock::ScopedLockType l (sampleLock);
        if (sample != nullptr) { const juce::ScopedLock g (garbageLock); sampleGarbage.add (sample); }
        sample = s;
    }
    sampleBusy = true;
    sampleDirty = true;
    return true;
}

void AutoFindAudioProcessor::ejectSample()
{
    {
        const juce::SpinLock::ScopedLockType l (sampleLock);
        if (sample != nullptr) { const juce::ScopedLock g (garbageLock); sampleGarbage.add (sample); }
        sample = nullptr;
    }
    publishLoop (nullptr);
}

AutoFindAudioProcessor::Sample::Ptr AutoFindAudioProcessor::getSample() const
{
    const juce::SpinLock::ScopedLockType l (sampleLock);
    return sample;
}

AutoFindAudioProcessor::Loop::Ptr AutoFindAudioProcessor::getLoop() const
{
    const juce::SpinLock::ScopedLockType l (loopLock);
    return loop;
}

static std::vector<float> wavePeaks (const juce::AudioBuffer<float>& b, int points)
{
    std::vector<float> w ((size_t) points, 0.0f);
    const int n = b.getNumSamples();
    if (n == 0) return w;
    float mx = 1e-6f;
    for (int p = 0; p < points; ++p)
    {
        const int a = (int) ((juce::int64) p * n / points), e = juce::jmax (a + 1, (int) ((juce::int64) (p + 1) * n / points));
        float v = 0.0f;
        for (int c = 0; c < b.getNumChannels(); ++c) v = juce::jmax (v, b.getMagnitude (c, a, juce::jmin (e, n) - a));
        w[(size_t) p] = v; mx = juce::jmax (mx, v);
    }
    for (auto& v : w) v /= mx;
    return w;
}

void AutoFindAudioProcessor::analyseSample()
{
    auto s0 = getSample();
    if (s0 == nullptr) { sampleBusy = false; return; }
    // Work on a copy, publish when done (the panel keeps showing the old values meanwhile).
    Sample::Ptr s = new Sample();
    s->name = s0->name; s->path = s0->path; s->audio = s0->audio; s->rate = s0->rate; s->seconds = s0->seconds;
    s->keyManual = s0->keyManual;

    std::vector<float> mono ((size_t) s->audio.getNumSamples(), 0.0f);
    for (int c = 0; c < s->audio.getNumChannels(); ++c)
        for (int i = 0; i < s->audio.getNumSamples(); ++i) mono[(size_t) i] += s->audio.getSample (c, i) / (float) s->audio.getNumChannels();
    double lr = 0.0;
    const auto low = af::downsample (mono.data(), (int) mono.size(), s->rate, lr);
    const auto k = af::detectKey (low, lr);
    s->detectedRoot = k.root; s->detectedMinor = k.minor; s->keyConfidence = k.confidence; s->prob = k.prob;
    s->root = k.root; s->minor = k.minor;
    s->altRoot = k.altRoot; s->altMinor = k.altMinor; s->pairSure = k.pairSure; s->altSure = k.altSure;
    {
        const auto mat = af::classifyMaterial (low, lr, k);
        s->kind = (int) mat.kind;
        if (mat.kind != af::Material::tonal)
        {
            const auto h = mat.kind == af::Material::oneShot ? af::detectHitPitch (mono, s->rate) : af::detectLoopHitPitch (low, lr);
            if (h.valid()) { s->hitMidi = h.midi; s->detectedRoot = s->root = h.pitchClass(); s->detectedMinor = s->minor = false; s->keyConfidence = h.clarity; }
            else s->kind = 0;
        }
    }
    int fr = -1; bool fm = false;
    if (af::keyFromFilename (s->name.toStdString(), fr, fm)) { s->root = fr; s->minor = s->kind != 0 ? false : fm; s->keyFromName = true; s->keyConfidence = 1.0f; }
    if (s0->keyManual) { s->root = s0->root; s->minor = s0->minor; }

    af::TempoOptions to;
    to.loopLength = true;
    to.filenameBpm = af::bpmFromFilename (s->name.toStdString());
    to.hostBpm = uiHostBpm.load();
    const auto t = af::detectTempo (low, lr, to);
    s->bpm = t.bpm > 0 ? t.bpm : (uiHostBpm.load() > 0 ? uiHostBpm.load() : 120.0);
    s->bpmFromName = t.fromFilename; s->bpmConfidence = t.fromFilename ? 1.0f : t.confidence;
    s->bars = t.bars > 0 ? t.bars : afrender::barsFor (s->seconds, s->bpm);
    s->wave = wavePeaks (s->audio, 400);
    {
        const juce::SpinLock::ScopedLockType l (sampleLock);
        if (sample.get() != s0.get()) { sampleBusy = false; return; }   // replaced meanwhile
        { const juce::ScopedLock g (garbageLock); sampleGarbage.add (sample); }
        sample = s;
    }
    sampleBusy = false;
}

void AutoFindAudioProcessor::setSampleKeyByHand (int root, bool minor)
{
    auto s0 = getSample();
    if (s0 == nullptr) return;
    Sample::Ptr s = new Sample (*s0);
    if (root < 0) { s->root = s->detectedRoot; s->minor = s->detectedMinor; s->keyManual = false; }
    else { s->root = keymath::wrap12 (root); s->minor = minor; s->keyManual = true; }
    const juce::SpinLock::ScopedLockType l (sampleLock);
    { const juce::ScopedLock g (garbageLock); sampleGarbage.add (sample); }
    sample = s;
}

void AutoFindAudioProcessor::setSampleBpm (double bpm)
{
    auto s0 = getSample();
    if (s0 == nullptr || bpm < 30 || bpm > 400) return;
    Sample::Ptr s = new Sample (*s0);
    s->bpm = bpm;
    s->bars = afrender::barsFor (s->seconds, bpm);
    const juce::SpinLock::ScopedLockType l (sampleLock);
    { const juce::ScopedLock g (garbageLock); sampleGarbage.add (sample); }
    sample = s;
}

keymath::ShiftPlan AutoFindAudioProcessor::samplePlan (const Sample& s) const
{
    if (s.kind != 0)
        return keymath::planHit (s.root, juce::roundToInt (pSongRoot->load()), pSongMode->load() > 0.5f, pAnyNote->load() > 0.5f, juce::roundToInt (pNudge->load()));
    return keymath::plan (s.root, s.minor, juce::roundToInt (pSongRoot->load()), pSongMode->load() > 0.5f,
                          pRelative->load() > 0.5f, juce::roundToInt (pNudge->load()));
}

juce::String AutoFindAudioProcessor::hitWord (const juce::String& name)
{
    const auto n = name.toLowerCase();
    for (auto* w : { "808", "kick", "clap", "snare", "rim", "tom", "perc", "conga", "bongo", "cowbell", "shaker", "hat" })
        if (n.contains (w)) return juce::String (w).toUpperCase();
    return "HIT";
}

afrender::LoopSpec AutoFindAudioProcessor::loopSpec (const Sample& s, double hostBpm) const
{
    afrender::LoopSpec spec;
    spec.srcBpm = s.bpm; spec.bars = s.bars; spec.rate = sr;
    // Half / double time: play at the multiple of the song tempo closest to the sample's own (a 90 BPM loop in a
    // 174 BPM song plays half-time at 87, not squashed to 174).
    const double host = hostBpm > 0 ? hostBpm : s.bpm;
    double best = host;
    for (double m : { 0.5, 2.0 })
        if (std::abs (std::log2 (s.bpm / (host * m))) + 0.05 < std::abs (std::log2 (s.bpm / best))) best = host * m;
    spec.hostBpm = best;
    const auto p = samplePlan (s);
    spec.semis = songSet.load() && p.valid ? (float) p.total : (float) juce::roundToInt (pNudge->load());
    spec.formant = pVoice->load() > 0.5f;
    return spec;
}

juce::String AutoFindAudioProcessor::loopKey (const Sample& s, double hostBpm) const
{
    const auto sp = loopSpec (s, hostBpm);
    return juce::String::toHexString ((juce::pointer_sized_int) &s) + "|" + juce::String (s.root) + (s.minor ? "m" : "") + "|"
         + juce::String (sp.srcBpm, 3) + "|" + juce::String (sp.bars) + "|" + juce::String (sp.hostBpm, 2) + "|"
         + juce::String (sp.semis) + "|" + juce::String ((int) sp.formant) + "|" + juce::String (sp.rate) + "|" + juce::String (s.kind);
}

void AutoFindAudioProcessor::renderIfNeeded()
{
    auto s = getSample();
    if (s == nullptr || s->bpm <= 0.0 || sampleBusy.load()) return;
    const double host = uiHostBpm.load();
    const auto key = loopKey (*s, host);
    { auto l = getLoop(); if (l != nullptr && l->key == key) return; }
    const juce::ScopedLock rl (renderLock);
    renderBusy = true;
    const auto spec = loopSpec (*s, host);
    Loop::Ptr l = new Loop();
    const auto src = afrender::resample (s->audio, s->rate, spec.rate);
    bool ok = false;
    if (s->kind == 1)
    {
        // A one-shot: pitched only (no tempo, no loop). It doesn't play in place of the track; DRAG WAV OUT gives it.
        afrender::renderOneShot (src, spec.rate, spec.semis, 1.0, spec.formant, l->audio);
        ok = l->audio.getNumSamples() > 0;
        l->oneShot = true;
    }
    else ok = afrender::renderLoop (src, spec, l->audio);
    if (ok)
    {
        // Stretching / shifting moves the phases, so peaks can come out several dB above the source (a -2.9 dBFS piano
        // loop rendered at +3.4). One constant gain keeps the loop at or under -1 dBFS for playback and export.
        const float pk = l->audio.getMagnitude (0, l->audio.getNumSamples());
        if (pk > afind::safePeak) { l->safetyGain = afind::safePeak / pk; l->audio.applyGain (l->safetyGain); }
        l->playBpm = spec.hostBpm; l->hostBpm = host > 0 ? host : spec.hostBpm;
        l->beats = juce::jmax (1.0, spec.bars * 4.0 * l->hostBpm / spec.hostBpm);
        l->rate = spec.rate; l->bars = spec.bars; l->semis = spec.semis; l->key = key;
        const auto p = samplePlan (*s);
        l->targetRoot = s->root >= 0 ? keymath::wrap12 (s->root + (int) spec.semis) : -1;
        l->targetMinor = s->minor;
        juce::ignoreUnused (p);
        l->wave = wavePeaks (l->audio, 400);
        if (getSample().get() == s.get()) publishLoop (l);
    }
    renderBusy = false;
}

void AutoFindAudioProcessor::publishLoop (Loop::Ptr l)
{
    const juce::SpinLock::ScopedLockType sl (loopLock);
    if (loop != nullptr) { const juce::ScopedLock g (garbageLock); loopGarbage.add (loop); }
    loop = l;
}

void AutoFindAudioProcessor::collectGarbage()
{
    // Only drop what the audio thread can't be holding (its copy is checked under the same lock).
    const juce::SpinLock::ScopedLockType sl (loopLock);
    const juce::ScopedLock g (garbageLock);
    for (int i = loopGarbage.size(); --i >= 0;)
        if (loopGarbage.getObjectPointerUnchecked (i) != audioLoop.get() && loopGarbage.getObjectPointerUnchecked (i)->getReferenceCount() <= 1)
            loopGarbage.remove (i);
    for (int i = sampleGarbage.size(); --i >= 0;)
        if (sampleGarbage.getObjectPointerUnchecked (i)->getReferenceCount() <= 1) sampleGarbage.remove (i);
}

bool AutoFindAudioProcessor::renderNowForTest()
{
    if (sampleDirty.exchange (false)) analyseSample();
    renderIfNeeded();
    const juce::SpinLock::ScopedLockType sl (loopLock);
    audioLoop = loop;
    return loop != nullptr;
}

bool AutoFindAudioProcessor::waitIdleForTest (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < end)
    {
        if (! sampleBusy.load() && ! renderBusy.load() && ! sampleDirty.load()) return true;
        juce::Thread::sleep (10);
    }
    return false;
}

juce::File AutoFindAudioProcessor::exportFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("99Hertz").getChildFile ("AutoFind");
}

juce::File AutoFindAudioProcessor::exportLoop (juce::String& error, const juce::File& folderIn)
{
    if (! afind::gate::exportAllowed (upgraded.load())) { error = "EXPORT IS PART OF THE UPGRADE"; return {}; }
    auto l = getLoop(); auto s = getSample();
    if (l == nullptr || s == nullptr) { error = "DROP A SAMPLE FIRST"; return {}; }
    const auto folder = folderIn == juce::File() ? exportFolder() : folderIn;
    if (! folder.createDirectory()) { error = "CAN'T WRITE TO " + folder.getFullPathName().toUpperCase(); return {}; }
    juce::String name = s->name + " - " + (l->targetRoot >= 0 ? keymath::fileKeyName (l->targetRoot, l->targetMinor) : juce::String ("same key"))
                        + (l->oneShot ? juce::String() : " " + juce::String (juce::roundToInt (l->playBpm)) + " BPM");
    name = juce::File::createLegalFileName (name);
    auto f = folder.getChildFile (name + ".wav");
    f.deleteFile();
    // Two passes of the loop: easy to see it loops in the DAW, and it's still exactly whole bars.
    // 32-bit float, already at or under -1 dBFS (renderIfNeeded), so it never clips in any DAW.
    const int passes = l->oneShot ? 1 : 2;
    juce::AudioBuffer<float> two (l->audio.getNumChannels(), l->audio.getNumSamples() * passes);
    for (int c = 0; c < two.getNumChannels(); ++c)
        for (int k = 0; k < passes; ++k) two.copyFrom (c, k * l->audio.getNumSamples(), l->audio, c, 0, l->audio.getNumSamples());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    if (os == nullptr) { error = "CAN'T WRITE " + f.getFileName().toUpperCase(); return {}; }
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (l->rate)
                                          .withNumChannels (two.getNumChannels()).withBitsPerSample (32)
                                          .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (w == nullptr) { error = "CAN'T WRITE A WAV HERE"; return {}; }
    w->writeFromAudioSampleBuffer (two, 0, two.getNumSamples());
    w.reset();
    return f;
}

// ── State ────────────────────────────────────────────────────────────────────
void AutoFindAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    for (auto* n : { "Track", "Sample" }) state.removeChild (state.getChildWithName (n), nullptr);
    state.setProperty ("songSet", songSet.load(), nullptr);
    {
        const auto f = getFound (trackTarget);
        juce::ValueTree t ("Track");
        t.setProperty ("root", f.root, nullptr); t.setProperty ("minor", f.minor, nullptr);
        t.setProperty ("confidence", f.confidence, nullptr); t.setProperty ("bpm", f.bpm, nullptr);
        t.setProperty ("manual", f.manual, nullptr);
        t.setProperty ("isHit", f.isHit, nullptr); t.setProperty ("hitMidi", f.hitMidi, nullptr);
        t.setProperty ("altRoot", f.altRoot, nullptr); t.setProperty ("altMinor", f.altMinor, nullptr);
        t.setProperty ("pairSure", f.pairSure, nullptr); t.setProperty ("altSure", f.altSure, nullptr);
        juce::String ch; for (float v : f.chroma) ch << juce::String (v, 3) << " ";
        t.setProperty ("chroma", ch.trim(), nullptr);
        juce::String pr; for (float v : f.prob) pr << juce::String (v, 4) << " ";
        t.setProperty ("prob", pr.trim(), nullptr);
        {
            const juce::SpinLock::ScopedLockType l (foundLock);
            t.setProperty ("heardRoot", heardTrack.root, nullptr); t.setProperty ("heardMinor", heardTrack.minor, nullptr);
        }
        state.addChild (t, -1, nullptr);
    }
    if (auto s = getSample())
    {
        // The audio goes in the session (FLAC): a Logic region drop lives in a temp folder that won't be there later.
        juce::ValueTree t ("Sample");
        t.setProperty ("name", s->name, nullptr); t.setProperty ("path", s->path, nullptr);
        t.setProperty ("rate", s->rate, nullptr);
        t.setProperty ("root", s->root, nullptr); t.setProperty ("minor", s->minor, nullptr);
        t.setProperty ("keyManual", s->keyManual, nullptr); t.setProperty ("bpm", s->bpm, nullptr);
        juce::MemoryBlock mb;
        {
            juce::FlacAudioFormat flac;
            std::unique_ptr<juce::OutputStream> os (new juce::MemoryOutputStream (mb, false));
            auto w = flac.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (s->rate)
                                                   .withNumChannels (s->audio.getNumChannels()).withBitsPerSample (24));
            if (w != nullptr) w->writeFromAudioSampleBuffer (s->audio, 0, s->audio.getNumSamples());
        }
        if (mb.getSize() > 0) t.setProperty ("flac", juce::var (mb), nullptr);
        state.addChild (t, -1, nullptr);
    }
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void AutoFindAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    const auto track = state.getChildWithName ("Track").createCopy();
    const auto smp = state.getChildWithName ("Sample").createCopy();
    const bool set = (bool) state.getProperty ("songSet", false);
    for (auto* n : { "Track", "Sample" }) state.removeChild (state.getChildWithName (n), nullptr);
    settingState = true;
    apvts.replaceState (state);
    settingState = false;
    songSet = set;

    if (track.isValid() && (int) track.getProperty ("root", -1) >= 0)
    {
        Found f;
        f.root = track.getProperty ("root"); f.minor = track.getProperty ("minor");
        f.confidence = track.getProperty ("confidence"); f.bpm = track.getProperty ("bpm");
        f.manual = track.getProperty ("manual"); f.tonality = 1.0f;
        f.isHit = track.getProperty ("isHit", false); f.hitMidi = track.getProperty ("hitMidi", -1.0);
        f.altRoot = track.getProperty ("altRoot", -1); f.altMinor = track.getProperty ("altMinor", false);
        f.pairSure = track.getProperty ("pairSure", 0.0f); f.altSure = track.getProperty ("altSure", 0.0f);
        auto ch = juce::StringArray::fromTokens (track.getProperty ("chroma").toString(), " ", "");
        for (int i = 0; i < 12 && i < ch.size(); ++i) f.chroma[(size_t) i] = ch[i].getFloatValue();
        auto pr = juce::StringArray::fromTokens (track.getProperty ("prob").toString(), " ", "");
        for (int i = 0; i < 24 && i < pr.size(); ++i) f.prob[(size_t) i] = pr[i].getFloatValue();
        const juce::SpinLock::ScopedLockType l (foundLock);
        found[trackTarget] = f;
        heardTrack = f;
        if (f.manual) { heardTrack.root = track.getProperty ("heardRoot", -1); heardTrack.minor = track.getProperty ("heardMinor", false); heardTrack.manual = false; }
        listening[trackTarget] = f;
        trackRootA = f.root; trackMinorA = f.minor; trackHitA = f.isHit;
        learning[trackTarget] = false;   // a saved session already knows its track
    }
    if (smp.isValid())
    {
        if (auto* mb = smp.getProperty ("flac").getBinaryData())
        {
            juce::FlacAudioFormat flac;
            std::unique_ptr<juce::AudioFormatReader> r (flac.createReaderFor (new juce::MemoryInputStream (*mb, false), true));
            if (r != nullptr)
            {
                juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
                r->read (&b, 0, b.getNumSamples(), 0, true, true);
                juce::String err;
                if (loadSampleAudio (std::move (b), r->sampleRate, smp.getProperty ("name"), smp.getProperty ("path"), err))
                {
                    analyseSample();   // synchronous: the session opens with the same key + tempo
                    if ((bool) smp.getProperty ("keyManual", false)) setSampleKeyByHand (smp.getProperty ("root"), smp.getProperty ("minor"));
                    const double bpm = smp.getProperty ("bpm", 0.0);
                    if (auto s = getSample(); s != nullptr && bpm > 0 && std::abs (bpm - s->bpm) > 0.01) setSampleBpm (bpm);
                    sampleDirty = false;
                }
            }
        }
    }
}

juce::AudioProcessorEditor* AutoFindAudioProcessor::createEditor() { return new AutoFindAudioProcessorEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AutoFindAudioProcessor(); }
