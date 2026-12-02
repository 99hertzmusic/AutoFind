#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include "Features.h"
#include "Analysis.h"
#include "KeyMath.h"
#include "Render.h"
#include "Licence/Licence.h"

// AutoFind: the key + tempo finder that moves audio into the song's key.
//  ON A TRACK: LEARN listens, shows the key (and how sure) + tempo, works out the smallest shift into the SONG key and
//  (upgrade) pitch-shifts the track live. Tempo is shown, not changed.
//  DROP A SAMPLE: reads its key + tempo, (upgrade) plays it in the song key at the song tempo, locked to the host
//  bars, in place of the track input; DRAG WAV OUT exports it.
//  SONG KEY: picked on the panel (DAWs don't tell plugins the key) or (upgrade) learned from the side chain.
// The free / upgrade split lives in Features.h (afind::gate).
class AutoFindAudioProcessor : public juce::AudioProcessor,
                               private juce::AudioProcessorValueTreeState::Listener,
                               private juce::Timer
{
public:
    AutoFindAudioProcessor();
    ~AutoFindAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "AutoFind"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // ── Licence ─────────────────────────────────────────────────────────────
    hz::Licence licence { afind::licenceProduct };
    hz::LicenceInfo licenceInfo;                 // message thread
    std::atomic<bool> upgraded { false };        // audio + worker threads read this
    std::atomic<int> licenceVersion { 0 };       // bumps on every change, so open editors can follow
    void setLicenceInfo (const hz::LicenceInfo& i) { licenceInfo = i; upgraded.store (i.unlocked()); ++licenceVersion; }
    std::unique_ptr<hz::LicenceWatcher> licenceWatcher;

    // ── What was found ──────────────────────────────────────────────────────
    struct Found
    {
        int root = -1; bool minor = false;          // -1 = nothing yet
        float confidence = 0.0f, tonality = 0.0f;
        double bpm = 0.0; float bpmConfidence = 0.0f;
        std::array<float, 12> chroma {};
        std::array<float, 24> prob {};
        bool manual = false;                        // set by hand (the key menu)
        // TWO GUESSES: the runner-up from another key pair, and how sure each one is (0..1).
        int altRoot = -1; bool altMinor = false; float pairSure = 0.0f, altSure = 0.0f;
        bool close() const { return altRoot >= 0 && altSure >= 0.5f * pairSure; }   // worth checking the other one
        // A HIT (drums / one-shot): root is then the hit's note (pitch class), not a key.
        bool isHit = false; double hitMidi = -1.0; float hitClarity = 0.0f;
        juce::String why;                           // how the audio was judged (tests + tooltip)
        bool valid() const { return root >= 0; }
    };
    // Material decided from the audio: tonal music gets a key; hits (drums, one-shots) get a note.
    static juce::String hitWord (const juce::String& name);   // "CLAP" / "KICK" / ... from a name, else "HIT"
    enum Target { trackTarget = 0, songTarget = 1 };
    Found getFound (int target) const;      // the key in use (track) / last learned (song)
    Found getListening (int target) const;  // the newest analysis while LEARN listens (the screen follows it)
    void setTrackKeyByHand (int root, bool minor);  // root -1 = back to what LEARN heard
    void setSongKey (int root, bool minor);         // picker / learned (sets the parameters)
    bool songKeySet() const { return songSet.load(); }

    // ── LEARN ───────────────────────────────────────────────────────────────
    void requestLearn (int target);                // LEARN (track) / LEARN SONG KEY (side chain). Again = stop.
    bool isLearning (int target) const { return learning[(size_t) target].load(); }
    float learnProgress (int target) const { return progress[(size_t) target].load(); }
    bool heardSignal (int target) const { return heard[(size_t) target].load(); }
    bool sidechainConnected() const;

    // ── The shift (what runs, after the gate) ──────────────────────────────
    struct Effective
    {
        keymath::ShiftPlan plan;        // track -> song (invalid until both keys are known)
        bool liveAllowed = false;       // upgrade
        bool shifting = false;          // live shift is actually changing the sound
        bool samplePlaying = false;     // a dropped sample is replacing the input
    };
    Effective resolve() const;
    int latencySamples() const { return latency; }

    // ── DROP A SAMPLE ──────────────────────────────────────────────────────
    struct Sample : juce::ReferenceCountedObject
    {
        using Ptr = juce::ReferenceCountedObjectPtr<Sample>;
        juce::String name, path;
        juce::AudioBuffer<float> audio;             // at the session rate
        double rate = 44100.0, seconds = 0.0;
        int root = -1; bool minor = false; float keyConfidence = 0.0f;
        bool keyFromName = false, keyManual = false;
        int detectedRoot = -1; bool detectedMinor = false;
        double bpm = 0.0; int bars = 1; bool bpmFromName = false; float bpmConfidence = 0.0f;
        int kind = 0;                               // af::Material: 0 tonal, 1 one-shot, 2 drum loop
        double hitMidi = -1.0;                      // one-shot / drum loop: the hit's pitch
        int altRoot = -1; bool altMinor = false; float pairSure = 0.0f, altSure = 0.0f;
        std::array<float, 24> prob {};
        std::vector<float> wave;                    // 400 peak values for the screen
    };
    struct Loop : juce::ReferenceCountedObject
    {
        using Ptr = juce::ReferenceCountedObjectPtr<Loop>;
        juce::AudioBuffer<float> audio;             // one loop at the song tempo + key
        double hostBpm = 120.0, rate = 44100.0; int bars = 1; float semis = 0.0f;
        float safetyGain = 1.0f;                    // constant gain that brought the render's peak to -1 dBFS (1 = none)
        bool oneShot = false;                       // a pitched one-shot (no loop, no playback in place of the track)
        double playBpm = 120.0;                     // what it plays at: the song tempo, or half / double it (closest to the sample's own)
        double beats = 4.0;                         // song beats per loop
        int targetRoot = -1; bool targetMinor = false;
        juce::String key;                           // what it was made from (re-render when this changes)
        std::vector<float> wave;
    };
    bool loadSample (const juce::File& f, juce::String& error);   // message thread: reads, then analyses in the background
    bool loadSampleAudio (juce::AudioBuffer<float> audio, double rate, const juce::String& name, const juce::String& path, juce::String& error);
    void ejectSample();
    void setSampleKeyByHand (int root, bool minor);  // root -1 = back to what was found
    void setSampleBpm (double bpm);                  // x2 / /2 from the panel
    Sample::Ptr getSample() const;
    Loop::Ptr getLoop() const;
    bool isAnalysingSample() const { return sampleBusy.load(); }
    bool isRendering() const { return renderBusy.load(); }
    // DRAG WAV OUT: writes the current loop (2 passes) to Music/99Hertz/AutoFind. Returns the file or {}.
    juce::File exportLoop (juce::String& error, const juce::File& folder = {});
    static juce::File exportFolder();
    bool renderNowForTest();                         // synchronous render (tests)
    bool waitIdleForTest (int ms);

    // ── UI feedback ─────────────────────────────────────────────────────────
    std::atomic<double> uiHostBpm { 0.0 }, uiPpq { 0.0 };
    std::atomic<bool> uiPlaying { false };
    std::atomic<float> uiInPeak { 0.0f }, uiOutPeak { 0.0f }, uiShiftMix { 0.0f }, uiLoopPos { -1.0f };

    // ── Test hooks ─────────────────────────────────────────────────────────
    void setTrackFoundForTest (int root, bool minor, double bpm = 0.0);

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged (const juce::String& id, float) override;
    void timerCallback() override;
    friend class AutoFindWorker;
    void workerTick();
    void analyseLearning (int target, bool final);
    void analyseSample();
    void renderIfNeeded();
    juce::String loopKey (const Sample& s, double hostBpm) const;
    afrender::LoopSpec loopSpec (const Sample& s, double hostBpm) const;
    void publishLoop (Loop::Ptr l);
    void collectGarbage();

    std::atomic<float>* pSongRoot = nullptr; std::atomic<float>* pSongMode = nullptr; std::atomic<float>* pShift = nullptr;
    std::atomic<float>* pNudge = nullptr; std::atomic<float>* pRelative = nullptr; std::atomic<float>* pVoice = nullptr;
    std::atomic<float>* pPlay = nullptr; std::atomic<float>* pAnyNote = nullptr;
    keymath::ShiftPlan samplePlan (const Sample& s) const;

    double sr = 44100.0;
    int maxBlock = 512, numCh = 2;

    // Found keys (worker / message thread write under foundLock; the audio thread reads the atomics below).
    mutable juce::SpinLock foundLock;
    std::array<Found, 2> found;
    Found heardTrack;                             // what LEARN heard (the menu can put it back)
    std::array<Found, 2> listening;
    std::atomic<int> trackRootA { -1 }; std::atomic<bool> trackMinorA { false }, trackHitA { false };
    std::atomic<bool> songSet { false };
    bool settingState = false;

    // Learning capture: low-passed + decimated mono (~11-12 kHz), written by the audio thread only.
    struct Capture
    {
        std::vector<float> buf;
        std::atomic<int> pos { 0 };
        std::atomic<bool> reset { false };
        juce::IIRFilter lp1, lp2;
        int phase = 0;
    };
    std::array<Capture, 2> capture;
    int decim = 4; double lowRate = 11025.0;
    std::array<std::atomic<bool>, 2> learning { { false, false } };
    std::array<std::atomic<float>, 2> progress { { 0.0f, 0.0f } };
    std::array<std::atomic<bool>, 2> heard { { false, false } };
    std::array<int, 2> analysedPos { { 0, 0 } };
    std::atomic<bool> songLearnDone { false };
    void captureBlock (int target, const juce::AudioBuffer<float>& buf, int firstCh, int chans, int n);

    // Live shift (audio thread).
    struct LiveShifter;                          // Signalsmith Stretch (defined in the .cpp)
    std::unique_ptr<LiveShifter> shifter;
    int latency = 0;
    juce::AudioBuffer<float> wet, dryLine;
    int dryWrite = 0;
    bool stretchRunning = false; int primed = 0;
    float mix = 0.0f, mixStep = 0.001f;
    float lastSemis = 1000.0f; bool lastVoice = false;
    std::array<float*, 2> inPtr {}, outPtr {};

    // Dropped sample + its rendered loop.
    mutable juce::SpinLock sampleLock;
    Sample::Ptr sample;
    std::atomic<bool> sampleBusy { false }, renderBusy { false }, sampleDirty { false };
    juce::String wantedLoopKey;
    mutable juce::SpinLock loopLock;
    Loop::Ptr loop;            // newest (message / worker)
    Loop::Ptr audioLoop;       // the audio thread's copy
    juce::CriticalSection garbageLock;
    juce::ReferenceCountedArray<Loop> loopGarbage;
    juce::ReferenceCountedArray<Sample> sampleGarbage;
    float playGain = 0.0f;
    std::unique_ptr<juce::Thread> worker;
    juce::CriticalSection renderLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoFindAudioProcessor)
};
