#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

class HardwareLookAndFeel;

// One lamp key bound to a bool parameter. A locked key opens the upgrade panel instead.
class ParamKey : public juce::TextButton
{
public:
    ParamKey (juce::RangedAudioParameter& param, const juce::String& label);
    void setLocked (bool l);
    void showValue (bool on);                         // the value that actually runs
    std::function<void()> onLockedClick;
    bool locked = false;
private:
    void clicked() override;
    juce::ParameterAttachment attachment;
    bool value = false;
};

// Dial that can be padlocked: a click on a locked dial opens the upgrade panel instead of turning it.
class Dial : public juce::Slider
{
public:
    bool locked = false;
    std::function<void()> onLockedClick;
    void mouseDown (const juce::MouseEvent& e) override        { if (locked) { if (onLockedClick) onLockedClick(); return; } Slider::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override        { if (! locked) Slider::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override          { if (! locked) Slider::mouseUp (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (! locked) Slider::mouseDoubleClick (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { if (! locked) Slider::mouseWheelMove (e, w); }
};

// Upgrade panel: what the upgrade adds, start the 7-day trial, paste a key, or buy.
class ProPanel : public juce::Component
{
public:
    explicit ProPanel (AutoFindAudioProcessor& p);
    void show (const juce::String& reason);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;   // click outside the card closes it
    void licenceChanged();
    std::function<void()> onLicenceChanged;
    void setMessage (const juce::String& text, bool isError);
private:
    void refresh();
    void licenceResult (const juce::String& error, const juce::String& okMessage);
    juce::Rectangle<int> card() const;
    AutoFindAudioProcessor& proc;
    juce::String reason, message;
    bool messageIsError = false, busy = false;
    juce::TextEditor emailBox, keyBox;
    juce::ToggleButton subscribe { "Send me tips and offers" };
    juce::TextButton trialButton { "START 7-DAY FREE TRIAL" }, unlockButton { "UNLOCK" },
                     buyButton { "GET THE UPGRADE" }, closeButton { "CLOSE" },
                     activateButton { "ACTIVATE THIS COMPUTER" }, moveButton { "MOVE TO ANOTHER COMPUTER" };
};

// The hero screen: TRACK key (how sure, tempo) | the key wheel with the live chroma | SONG key + the SHIFT.
class FinderView : public juce::Component, public juce::TooltipClient
{
public:
    explicit FinderView (AutoFindAudioProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    juce::String getTooltip() override;
    void tick (bool upgraded);                        // 30 Hz: smooth everything towards what's true now
    std::function<void()> onTrackKeyClick, onAltClick;
    juce::Rectangle<int> altArea() const { return { 22, 14 + 90, 256, 16 }; }
    juce::Rectangle<int> trackArea() const { return { 0, 0, 300, getHeight() }; }
    juce::Rectangle<int> songArea() const  { return { getWidth() - 300, 0, 300, getHeight() }; }
    juce::Rectangle<int> wheelArea() const { return { 300, 0, getWidth() - 600, getHeight() }; }

    // What the screen shows (set by the editor's timer).
    AutoFindAudioProcessor::Found track, song;
    bool learning = false, heard = false, songLearning = false;
    float learnProgress = 0.0f;
    AutoFindAudioProcessor::Effective eff;
    bool songSet = false, upgraded = false, shiftOn = true;
    int songRoot = 9; bool songMinor = true;
    double hostBpm = 0.0;
private:
    AutoFindAudioProcessor& proc;
    std::array<float, 24> prob {};    // smoothed
    std::array<float, 12> chroma {};  // smoothed
    float conf = 0.0f, shiftShown = 0.0f, shiftMix = 0.0f, level = 0.0f;
    double phase = 0.0;
};

// Drop zone + what the dropped sample is + the loop it plays (with a moving playhead).
class SampleView : public juce::Component, public juce::TooltipClient
{
public:
    explicit SampleView (AutoFindAudioProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    juce::String getTooltip() override;
    bool hover = false, receiving = false;
    juce::String message; bool messageIsError = false;
    std::function<void()> onKeyClick, onBpmClick;
    juce::Rectangle<int> keyArea() const { return { 10, 26, getWidth() / 2 - 10, 18 }; }
    juce::Rectangle<int> bpmArea() const { return { getWidth() / 2, 26, getWidth() / 2 - 10, 18 }; }
private:
    AutoFindAudioProcessor& proc;
};

// DRAG WAV OUT: drag it onto a track (or click to save it to Music/99Hertz/AutoFind).
class DragOutHandle : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit DragOutHandle (AutoFindAudioProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { dragged = false; }
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    bool locked = false;
    std::function<void()> onLockedClick;
    std::function<void (const juce::String& msg, bool isError)> onMessage;
private:
    AutoFindAudioProcessor& proc;
    bool dragged = false;
};

class AutoFindAudioProcessorEditor : public juce::AudioProcessorEditor,
                                     public juce::FileDragAndDropTarget,
                                     public juce::Timer   // public: the tests tick it
{
public:
    explicit AutoFindAudioProcessorEditor (AutoFindAudioProcessor&);
    ~AutoFindAudioProcessorEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void timerCallback() override;
    void parentHierarchyChanged() override;
    void openPro (const juce::String& reason) { proPanel.show (reason); }

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { sampleView.hover = true; sampleView.repaint(); }
    void fileDragExit (const juce::StringArray&) override            { sampleView.hover = false; sampleView.repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;
    void loadFile (const juce::File& f);

    // Test hooks
    void showTrackKeyMenuForTest() { showTrackKeyMenu (true); }

private:
    void showTrackKeyMenu (bool forTest = false);
    void showSampleKeyMenu();
    void showSampleBpmMenu();
    void renderBackground();
    void updateLocks();
    void say (const juce::String& m, bool isError = false) { flash = m; flashIsError = isError; flashUntil = juce::Time::getMillisecondCounter() + 3500; }

    AutoFindAudioProcessor& proc;
    std::unique_ptr<HardwareLookAndFeel> laf;
    juce::TooltipWindow tooltips { this, 500 };

    juce::TextButton learnButton { "LEARN" };
    FinderView finder;
    juce::OwnedArray<juce::TextButton> noteKeys;
    juce::TextButton minorKey { "MINOR" }, majorKey { "MAJOR" }, songLearnKey { "LEARN SONG KEY" };
    ParamKey shiftKey, relativeKey, voiceKey, playKey;
    Dial nudge;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> nudgeAtt;
    SampleView sampleView;
    DragOutHandle dragOut;
    juce::TextButton ejectKey { "EJECT" };
    juce::TextButton licenceButton;
    ProPanel proPanel;

    juce::Image background;
    juce::Rectangle<int> ledArea, secSong, secShift, secSample;
    juce::String ledLabel, ledText, ledRightLabel, ledRightText;
    bool ledWarn = false;
    float ledProgress = -1.0f;
    juce::String flash; bool flashIsError = false; juce::uint32 flashUntil = 0;
    int seenLicenceVersion = -1;
    bool menuOpen = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoFindAudioProcessorEditor)
};
