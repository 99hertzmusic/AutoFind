// AutoFind – UI (99Hertz hardware look: brushed panel, knurled dials, lit keys, LED screens)
#include "PluginEditor.h"
#include "BinaryData.h"
#include "PromiseDrop.h"
#include <cmath>

#if JucePlugin_Build_Standalone
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

using APP = AutoFindAudioProcessor;

namespace Pal
{
    static const juce::Colour panelTop  { 0xff202124 };
    static const juce::Colour panelBot  { 0xff141517 };
    static const juce::Colour screen    { 0xff060707 };
    static const juce::Colour silk      { 0xffe4e5e7 };
    static const juce::Colour silkMid   { 0xffb4b7bc };
    static const juce::Colour silkLo    { 0xff7d8086 };
    static const juce::Colour lampOff   { 0xff3a3b3f };
    static const juce::Colour accent    { 0xff3ec6ff };   // AutoFind sky cyan LED
    static const juce::Colour warn      { 0xffff5a3c };   // trial ended / errors
    static const juce::Colour level     { 0xfff4f1e6 };
}

// ── Fonts (embedded, OFL: Barlow Condensed + Share Tech Mono) ────────────────
namespace Fonts
{
    static juce::Typeface::Ptr load (const char* data, int size) { return juce::Typeface::createSystemTypefaceFor (data, (size_t) size); }
    static juce::Typeface::Ptr bold()  { static auto t = load (BinaryData::BarlowCondensedBold_ttf,     BinaryData::BarlowCondensedBold_ttfSize);     return t; }
    static juce::Typeface::Ptr semi()  { static auto t = load (BinaryData::BarlowCondensedSemiBold_ttf, BinaryData::BarlowCondensedSemiBold_ttfSize); return t; }
    static juce::Typeface::Ptr med()   { static auto t = load (BinaryData::BarlowCondensedMedium_ttf,   BinaryData::BarlowCondensedMedium_ttfSize);   return t; }
    static juce::Typeface::Ptr mono()  { static auto t = load (BinaryData::ShareTechMonoRegular_ttf,    BinaryData::ShareTechMonoRegular_ttfSize);    return t; }
    static juce::Font make (juce::Typeface::Ptr t, float size, float spacing = 0.0f)
    {
        return juce::Font (juce::FontOptions (t).withPointHeight (size).withKerningFactor (spacing));
    }
    static juce::Font silkBold (float s, float sp = 0.2f)  { return make (bold(), s, sp); }
    static juce::Font silkSemi (float s, float sp = 0.16f) { return make (semi(), s, sp); }
    static juce::Font silkMed  (float s, float sp = 0.14f) { return make (med(), s, sp); }
    static juce::Font led      (float s, float sp = 0.06f) { return make (mono(), s, sp); }
}

static float textWidth (const juce::Font& f, const juce::String& t)
{
    juce::GlyphArrangement ga; ga.addLineOfText (f, t, 0, 0);
    return ga.getBoundingBox (0, -1, true).getWidth();
}

static void glowText (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Justification j, juce::Colour c)
{
    g.setColour (c.withAlpha (0.18f));
    for (auto d : { juce::Point<float> (-1.0f, 0.0f), { 1.0f, 0.0f }, { 0.0f, -1.0f }, { 0.0f, 1.0f } })
        g.drawText (t, r.translated (d.x, d.y), j, false);
    g.setColour (c);
    g.drawText (t, r, j, false);
}

static void glowPath (juce::Graphics& g, const juce::Path& p, juce::Colour c, float w)
{
    g.setColour (c.withAlpha (0.12f)); g.strokePath (p, juce::PathStrokeType (w * 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (c.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (w * 2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (c);                   g.strokePath (p, juce::PathStrokeType (w,        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

static void drawScreen (juce::Graphics& g, juce::Rectangle<float> r, float rad = 5.0f)
{
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    g.fillRoundedRectangle (r.translated (0, 1.0f), rad);
    g.setColour (Pal::screen);
    g.fillRoundedRectangle (r, rad);
    g.setGradientFill (juce::ColourGradient (juce::Colours::black, 0, r.getY(), juce::Colours::transparentBlack, 0, r.getY() + 10.0f, false));
    g.fillRoundedRectangle (r, rad);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (r, rad, 1.0f);
}

static void drawScrew (juce::Graphics& g, juce::Point<float> c, float angle)
{
    const float R = 7.0f;
    juce::ColourGradient gr (juce::Colour (0xff7a7c81), c.x - 1.5f, c.y - 2.5f, juce::Colour (0xff1c1d1f), c.x + R, c.y + R, true);
    gr.addColour (0.6, juce::Colour (0xff3b3c40));
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.fillEllipse (c.x - R, c.y - R + 1.0f, 2 * R, 2 * R);
    g.setGradientFill (gr);
    g.fillEllipse (c.x - R, c.y - R, 2 * R, 2 * R);
    juce::Path slot;
    slot.addRoundedRectangle (-5.0f, -1.0f, 10.0f, 2.0f, 1.0f);
    g.setColour (juce::Colour (0xff101012));
    g.fillPath (slot, juce::AffineTransform::rotation (angle).translated (c));
}

static void padlock (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
{
    auto body = r.removeFromBottom (r.getHeight() * 0.58f);
    juce::Path shackle;
    shackle.addCentredArc (body.getCentreX(), body.getY(), body.getWidth() * 0.3f, r.getHeight() * 0.85f, 0,
                           -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    g.setColour (c);
    g.strokePath (shackle, juce::PathStrokeType (1.4f));
    g.fillRoundedRectangle (body, 1.5f);
}

static constexpr float dialStart = juce::MathConstants<float>::pi * 1.25f, dialEnd = juce::MathConstants<float>::pi * 2.75f;

// ── LookAndFeel: knurled dials + hardware keys ───────────────────────────────
class HardwareLookAndFeel : public juce::LookAndFeel_V4
{
public:
    HardwareLookAndFeel()
    {
        setColourScheme (juce::LookAndFeel_V4::getDarkColourScheme());
        setColour (juce::PopupMenu::backgroundColourId, Pal::panelTop);
        setColour (juce::PopupMenu::textColourId, Pal::silk);
        setColour (juce::PopupMenu::headerTextColourId, Pal::silkLo);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, Pal::accent.withAlpha (0.22f));
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0101113));
        setColour (juce::TooltipWindow::textColourId, Pal::silk);
        setColour (juce::TooltipWindow::outlineColourId, Pal::accent.withAlpha (0.5f));
    }
    juce::Font getPopupMenuFont() override { return Fonts::silkSemi (15.0f, 0.06f); }
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent) override
    {
        const auto f = Fonts::silkMed (14.0f, 0.02f);
        const int w = juce::jmin (360, (int) textWidth (f, text) + 22);
        const int lines = (int) std::ceil ((textWidth (f, text) + 22) / 360.0f);
        const int h = 10 + 17 * juce::jmax (1, lines);
        return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 24,
                                     pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h).constrainedWithin (parent);
    }
    void drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h) override
    {
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId)); g.fillRoundedRectangle (0, 0, (float) w, (float) h, 5.0f);
        g.setColour (findColour (juce::TooltipWindow::outlineColourId)); g.drawRoundedRectangle (0.5f, 0.5f, w - 1.0f, h - 1.0f, 5.0f, 1.0f);
        g.setColour (Pal::silk); g.setFont (Fonts::silkMed (14.0f, 0.02f));
        g.drawFittedText (text, juce::Rectangle<int> (11, 5, w - 22, h - 10), juce::Justification::centredLeft, 4);
    }

    const juce::Image& knobBody (int D)
    {
        auto& img = bodies[D];
        if (img.isValid()) return img;
        const float sc = 2.0f;
        img = juce::Image (juce::Image::ARGB, (int) (D * sc), (int) (D * sc) + (int) (D * 0.2f * sc), true);
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (sc));
        const float R = D * 0.5f;
        const juce::Point<float> c (R, R);
        const float rs = R * 0.705f, rc = R * 0.564f;
        for (int i = 0; i < 6; ++i)
        {
            g.setColour (juce::Colours::black.withAlpha (0.10f));
            const float e = rs + i * 1.2f;
            g.fillEllipse (c.x - e, c.y - e + R * 0.14f, 2 * e, 2 * e);
        }
        juce::Path skirt; skirt.addEllipse (c.x - rs, c.y - rs, 2 * rs, 2 * rs);
        g.setColour (juce::Colour (0xff0d0d0f)); g.fillPath (skirt);
        g.setColour (juce::Colour (0xff303135));
        for (int k = 0; k < 60; ++k)
        {
            juce::Path w;
            const float a0 = k * juce::MathConstants<float>::twoPi / 60.0f, a1 = a0 + juce::MathConstants<float>::twoPi / 120.0f;
            w.addPieSegment (c.x - rs, c.y - rs, 2 * rs, 2 * rs, a0, a1, 0.0f);
            g.fillPath (w);
        }
        g.setColour (juce::Colour (0xff050506)); g.drawEllipse (c.x - rs, c.y - rs, 2 * rs, 2 * rs, 1.0f);
        juce::ColourGradient sh (juce::Colours::white.withAlpha (0.16f), 0, c.y - rs, juce::Colours::black.withAlpha (0.42f), 0, c.y + rs, false);
        sh.addColour (0.38, juce::Colours::transparentWhite);
        g.setGradientFill (sh); g.fillPath (skirt);
        juce::ColourGradient cg (juce::Colour (0xff404145), c.x, c.y - rc * 0.48f, juce::Colour (0xff17181a), c.x, c.y + rc * 1.1f, true);
        cg.addColour (0.52, juce::Colour (0xff26272a));
        g.setGradientFill (cg);
        g.fillEllipse (c.x - rc, c.y - rc, 2 * rc, 2 * rc);
        g.setColour (juce::Colours::white.withAlpha (0.2f));
        g.drawEllipse (c.x - rc + 0.5f, c.y - rc + 0.5f, 2 * rc - 1.0f, 2 * rc - 1.0f, 0.6f);
        g.setColour (juce::Colour (0xff08080a));
        g.drawEllipse (c.x - rc, c.y - rc, 2 * rc, 2 * rc, 1.0f);
        return img;
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        const int D = juce::jmin (w, h);
        const float R = D * 0.5f;
        const juce::Point<float> c ((float) x + w * 0.5f, (float) y + R);
        const auto& props = s.getProperties();
        if (props.contains ("displayPos")) pos = (float) props["displayPos"];
        const int steps = (int) props.getWithDefault ("steps", 0);
        const bool locked = (bool) props.getWithDefault ("locked", false);
        const float angle = startAngle + juce::jlimit (0.0f, 1.0f, pos) * (endAngle - startAngle);
        if (locked) g.beginTransparencyLayer (0.55f);

        const int ticks = steps > 1 ? steps - 1 : 10;
        for (int k = 0; k <= ticks; ++k)
        {
            const float a = startAngle + k * (endAngle - startAngle) / ticks;
            const float sx = std::sin (a), sy = -std::cos (a);
            const bool strong = steps > 1 || k == 0 || k == ticks;
            g.setColour (juce::Colour (0xffd4d6da).withAlpha (strong ? 0.9f : 0.55f));
            g.drawLine (c.x + sx * R * 0.86f, c.y + sy * R * 0.86f, c.x + sx * R * 0.99f, c.y + sy * R * 0.99f, steps > 1 ? 1.6f : 1.3f);
        }
        {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, R * 0.79f, R * 0.79f, 0, startAngle, angle, true);
            g.setColour (Pal::accent.withAlpha (0.25f));
            g.strokePath (arc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (Pal::accent);
            g.strokePath (arc, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const auto& body = knobBody (D);
        g.drawImage (body, juce::Rectangle<float> (c.x - R, c.y - R, (float) D, (float) body.getHeight() / 2.0f));

        const float rc = R * 0.564f;
        const float sx = std::sin (angle), sy = -std::cos (angle);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawLine (c.x + sx * rc * 0.2f, c.y + sy * rc * 0.2f + 1.0f, c.x + sx * rc * 0.88f, c.y + sy * rc * 0.88f + 1.0f, D * 0.045f);
        g.setColour (juce::Colour (0xfff4f4f1));
        g.drawLine (c.x + sx * rc * 0.2f, c.y + sy * rc * 0.2f, c.x + sx * rc * 0.88f, c.y + sy * rc * 0.88f, D * 0.045f);
        if (locked)
        {
            g.endTransparencyLayer();
            // padlock badge on the cap
            auto badge = juce::Rectangle<float> (c.x - 9.0f, c.y - 10.0f, 18.0f, 20.0f);
            g.setColour (juce::Colour (0xff17181a).withAlpha (0.85f));
            g.fillEllipse (c.x - 11.0f, c.y - 11.0f, 22.0f, 22.0f);
            padlock (g, badge.reduced (3.5f, 3.0f), Pal::silk);
        }
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        if (b.getProperties().contains ("pill"))
        {
            auto r = b.getLocalBounds().toFloat().reduced (0.5f);
            const bool warnCol = (bool) b.getProperties()["warn"];
            const auto c = warnCol ? Pal::warn : Pal::accent;
            g.setColour (c.withAlpha (over ? 0.22f : 0.12f));
            g.fillRoundedRectangle (r, r.getHeight() / 2);
            g.setColour (c.withAlpha (0.7f));
            g.drawRoundedRectangle (r, r.getHeight() / 2, 1.0f);
            return;
        }
        auto r = b.getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (3.0f);
        const bool on = b.getToggleState() || down;
        if (on) r.translate (0.0f, 2.0f);
        const float rad = 6.0f;
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (r.translated (0.0f, on ? 1.0f : 3.0f), rad);
        g.setGradientFill (juce::ColourGradient (juce::Colour (over ? 0xff34353a : 0xff2e2f33), 0, r.getY(),
                                                 juce::Colour (0xff1c1d20), 0, r.getBottom(), false));
        g.fillRoundedRectangle (r, rad);
        g.setColour (juce::Colours::white.withAlpha (0.13f));
        g.drawLine (r.getX() + rad, r.getY() + 1.0f, r.getRight() - rad, r.getY() + 1.0f, 1.0f);
        g.setColour (juce::Colour (0xff050506));
        g.drawRoundedRectangle (r, rad, 1.0f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down) override
    {
        if (b.getProperties().contains ("pill"))
        {
            const bool warnCol = (bool) b.getProperties()["warn"];
            g.setFont (Fonts::led (11.5f, 0.1f));
            g.setColour (warnCol ? Pal::warn : Pal::accent);
            g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
            return;
        }
        const bool locked = (bool) b.getProperties().getWithDefault ("locked", false);
        const bool on  = b.getToggleState() && ! locked;
        const bool lockedOn = locked && (bool) b.getProperties().getWithDefault ("lockedOn", false);   // locked, but on (e.g. TRUE PEAK in free)
        const bool lit = on || ((bool) b.getProperties().getWithDefault ("lit", false) && ! locked) || lockedOn;
        auto r = b.getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (3.0f);
        if (on || down) r.translate (0.0f, 2.0f);
        const bool small = r.getHeight() < 34.0f;

        const float lw = small ? 20.0f : 30.0f, lh = small ? 3.0f : 4.0f;
        auto lamp = juce::Rectangle<float> (r.getCentreX() - lw / 2, r.getY() + (small ? 6.0f : 9.0f), lw, lh);
        if (lit)
        {
            g.setColour (Pal::accent.withAlpha (lockedOn ? 0.12f : 0.25f));
            g.fillRoundedRectangle (lamp.expanded (3.0f, 2.5f), 3.0f);
            g.setColour (Pal::accent.withAlpha (lockedOn ? 0.6f : 1.0f));
        }
        else g.setColour (Pal::lampOff);
        g.fillRoundedRectangle (lamp, lh / 2);

        if (locked)
            padlock (g, { r.getRight() - 17.0f, r.getY() + 6.0f, 9.0f, 11.0f }, Pal::silkLo);
        g.setFont (Fonts::silkSemi (small ? 12.0f : 14.5f, 0.14f));
        g.setColour (on ? juce::Colour (0xfff2f2ef) : Pal::silkMid.withAlpha (b.isEnabled() ? 1.0f : 0.5f));
        g.drawText (b.getButtonText(), r.withTrimmedTop (lamp.getBottom() - r.getY()), juce::Justification::centred);
    }

private:
    std::map<int, juce::Image> bodies;
};

// ── ProPanel ──────────────────────────────────────────────────────────────────
static void styleBox (juce::TextEditor& t, const juce::String& placeholder)
{
    t.setColour (juce::TextEditor::backgroundColourId, Pal::screen);
    t.setColour (juce::TextEditor::textColourId, Pal::accent);
    t.setColour (juce::TextEditor::outlineColourId, Pal::lampOff);
    t.setColour (juce::TextEditor::focusedOutlineColourId, Pal::accent);
    t.setColour (juce::CaretComponent::caretColourId, Pal::accent);
    t.setFont (Fonts::led (15.0f, 0.02f));
    t.setTextToShowWhenEmpty (placeholder, Pal::silkLo);
    t.setIndents (10, 10);
    t.setSelectAllWhenFocused (true);
}

ProPanel::ProPanel (AutoFindAudioProcessor& p) : proc (p)
{
    styleBox (emailBox, "you@email.com");
    styleBox (keyBox, "99HZ-...");
    subscribe.setColour (juce::ToggleButton::textColourId, Pal::silkMid);
    subscribe.setColour (juce::ToggleButton::tickColourId, Pal::accent);
    subscribe.setColour (juce::ToggleButton::tickDisabledColourId, Pal::silkLo);
    for (auto* c : std::initializer_list<juce::Component*> { &emailBox, &keyBox, &subscribe, &trialButton, &unlockButton, &buyButton, &closeButton,
                                                             &activateButton, &moveButton })
        addAndMakeVisible (c);
    activateButton.getProperties().set ("lit", true);
    buyButton.getProperties().set ("lit", true);
    trialButton.getProperties().set ("lit", true);

    closeButton.onClick = [this] { setVisible (false); };
    buyButton.onClick = []
    {
        juce::URL (afind::buyUrl).launchInDefaultBrowser();
    };
    // UNLOCK: a trial key is saved at once; a pro key activates this computer first (needs the internet once).
    unlockButton.onClick = [this]
    {
        busy = true; message = "ACTIVATING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.unlock (keyBox.getText(), [safe] (hz::LicenceInfo info, juce::String error)
        {
            if (safe == nullptr) return;
            if (error.isEmpty() && info.unlocked()) safe->keyBox.clear();
            safe->licenceResult (error, info.kind == hz::LicenceInfo::pro ? "UPGRADE UNLOCKED. THANK YOU!" : "UPGRADE TRIAL UNLOCKED");
        });
    };
    activateButton.onClick = [this]
    {
        busy = true; message = "ACTIVATING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.activate ([safe] (hz::LicenceInfo, juce::String error)
        {
            if (safe != nullptr) safe->licenceResult (error, "ACTIVATED. THANK YOU!");
        });
    };
    moveButton.onClick = [this]
    {
        busy = true; message = "MOVING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.deactivate ([safe] (hz::LicenceInfo, juce::String error)
        {
            if (safe != nullptr) safe->licenceResult (error, "DONE. PASTE YOUR KEY ON THE OTHER COMPUTER");
        });
    };
    trialButton.onClick = [this]
    {
        const auto email = emailBox.getText().trim();
        if (! email.containsChar ('@') || ! email.fromFirstOccurrenceOf ("@", false, false).containsChar ('.'))
        {
            message = "ENTER YOUR EMAIL TO START THE TRIAL"; messageIsError = true; refresh(); return;
        }
        busy = true; message = "STARTING YOUR TRIAL..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.requestTrial (email, subscribe.getToggleState(), [safe] (hz::LicenceInfo info, juce::String error)
        {
            if (safe == nullptr) return;
            safe->busy = false;
            if (info.unlocked())
            {
                safe->proc.setLicenceInfo (info);
                safe->message = "UPGRADE UNLOCKED FOR 7 DAYS. YOUR KEY IS ON ITS WAY BY EMAIL.";
                safe->messageIsError = false;
                if (safe->onLicenceChanged) safe->onLicenceChanged();
            }
            else { safe->message = error.toUpperCase(); safe->messageIsError = true; }
            safe->refresh();
        });
    };
}

// After any licence request: re-read what's saved (the truth for this instance), then say how it went.
void ProPanel::licenceResult (const juce::String& error, const juce::String& okMessage)
{
    busy = false;
    proc.setLicenceInfo (proc.licence.check());
    message = error.isNotEmpty() ? error.toUpperCase() : okMessage;
    messageIsError = error.isNotEmpty();
    if (onLicenceChanged) onLicenceChanged();
    refresh();
}

void ProPanel::setMessage (const juce::String& text, bool isError)
{
    message = text; messageIsError = isError;
    refresh();
}

void ProPanel::licenceChanged()
{
    if (isVisible()) refresh();
}

void ProPanel::show (const juce::String& why)
{
    reason = why; message = {}; messageIsError = false;
    refresh();
    setVisible (true);
    toFront (true);
}

juce::Rectangle<int> ProPanel::card() const { return getLocalBounds().withSizeKeepingCentre (600, 456); }

void ProPanel::refresh()
{
    const auto k = proc.licenceInfo.kind;
    const bool canTrial = k == hz::LicenceInfo::none || k == hz::LicenceInfo::invalid;
    const bool isPro = k == hz::LicenceInfo::pro;
    const bool needsAct = k == hz::LicenceInfo::needsActivation;
    emailBox.setVisible (canTrial); subscribe.setVisible (canTrial); trialButton.setVisible (canTrial);
    keyBox.setVisible (! isPro && ! needsAct); unlockButton.setVisible (! isPro && ! needsAct); buyButton.setVisible (! isPro && ! needsAct);
    activateButton.setVisible (needsAct); moveButton.setVisible (isPro);
    for (auto* b : { &trialButton, &unlockButton, &activateButton, &moveButton }) b->setEnabled (! busy);
    getProperties().set ("hzMessage", message);
    trialButton.setButtonText (busy ? "STARTING..." : "START 7-DAY FREE TRIAL");
    resized();
    repaint();
}

void ProPanel::resized()
{
    const auto c = card();
    const int x = c.getX() + 36, w = c.getWidth() - 72;
    emailBox.setBounds (x, c.getY() + 222, w - 232, 38);
    trialButton.setBounds (x + w - 220, c.getY() + 218, 220, 46);
    subscribe.setBounds (x - 4, c.getY() + 264, 260, 24);
    keyBox.setBounds (x, c.getY() + 320, w - 232, 38);
    unlockButton.setBounds (x + w - 220, c.getY() + 316, 220, 46);
    buyButton.setBounds (x, c.getBottom() - 62, 220, 46);
    closeButton.setBounds (x + w - 120, c.getBottom() - 62, 120, 46);
    activateButton.setBounds (x, c.getY() + 218, 280, 46);
    moveButton.setBounds (x, c.getBottom() - 62, 270, 46);
}

void ProPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! card().contains (e.getPosition())) setVisible (false);
}

void ProPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.62f));
    const auto c = card().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillRoundedRectangle (c.translated (0, 8.0f).expanded (4.0f), 12.0f);
    g.setGradientFill (juce::ColourGradient (Pal::panelTop.brighter (0.04f), 0, c.getY(), Pal::panelBot, 0, c.getBottom(), false));
    g.fillRoundedRectangle (c, 10.0f);
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawRoundedRectangle (c.reduced (0.5f), 10.0f, 1.0f);

    const float x = c.getX() + 36.0f, w = c.getWidth() - 72.0f;
    g.setFont (Fonts::silkSemi (12.0f, 0.34f));
    g.setColour (juce::Colour (0xffa9adb3));
    g.drawText ("99HERTZ", juce::Rectangle<float> (x, c.getY() + 24.0f, w, 14.0f), juce::Justification::centredLeft);
    const auto titleFont = Fonts::silkBold (28.0f, 0.06f);
    g.setFont (titleFont);
    g.setColour (Pal::silk);
    g.drawText ("AUTOFIND", juce::Rectangle<float> (x, c.getY() + 38.0f, w, 34.0f), juce::Justification::centredLeft);
    if (! proc.licenceInfo.isProKey())
    {
        g.setColour (Pal::accent);
        g.drawText ("UPGRADE", juce::Rectangle<float> (x + textWidth (titleFont, "AUTOFIND") + 9.0f, c.getY() + 38.0f, 160.0f, 34.0f), juce::Justification::centredLeft);
    }

    const auto k = proc.licenceInfo.kind;
    juce::String sub = reason;
    if (k == hz::LicenceInfo::trial)             sub = "TRIAL: " + proc.licenceInfo.daysLeftText();
    else if (k == hz::LicenceInfo::trialExpired) sub = "YOUR FREE TRIAL HAS ENDED";
    else if (proc.licenceInfo.isProKey())        sub = proc.licenceInfo.licensedText();
    else if (sub.isEmpty())                      sub = "TRY EVERY UPGRADE FEATURE FREE FOR 7 DAYS";
    g.setFont (Fonts::led (14.0f, 0.08f));
    glowText (g, sub, { x, c.getY() + 78.0f, w, 18.0f }, juce::Justification::centredLeft, k == hz::LicenceInfo::trialExpired ? Pal::warn : Pal::accent);

    const char* feats[] = { "Live shift: the track moves into the song key as it plays",
                            "Drop a sample: it plays in the song key, at the song tempo",
                            "Drag the shifted WAV out onto a track",
                            "Learn the song key from the side chain" };
    g.setFont (Fonts::silkMed (16.0f, 0.03f));
    for (int i = 0; i < 4; ++i)
    {
        const float y = c.getY() + 106.0f + i * 22.0f;
        g.setColour (Pal::accent);
        g.fillEllipse (x + 1.0f, y + 7.0f, 6.0f, 6.0f);
        g.setColour (Pal::silk);
        g.drawText (feats[i], juce::Rectangle<float> (x + 16.0f, y, w - 16.0f, 20.0f), juce::Justification::centredLeft);
    }

    g.setFont (Fonts::silkSemi (12.5f, 0.16f));
    g.setColour (Pal::silkMid);
    if (k == hz::LicenceInfo::none || k == hz::LicenceInfo::invalid)
        g.drawText ("NO CARD NEEDED. AFTER 7 DAYS IT GOES BACK TO FREE.", juce::Rectangle<float> (x, c.getY() + 200.0f, w, 14.0f), juce::Justification::centredLeft);
    if (k == hz::LicenceInfo::needsActivation)
        g.drawText ("YOUR KEY IS SAVED. ONE CLICK TO ACTIVATE THIS COMPUTER.", juce::Rectangle<float> (x, c.getY() + 200.0f, w, 14.0f), juce::Justification::centredLeft);
    if (! proc.licenceInfo.isProKey())
        g.drawText ("ALREADY BOUGHT IT? PASTE YOUR KEY", juce::Rectangle<float> (x, c.getY() + 302.0f, w, 14.0f), juce::Justification::centredLeft);

    if (message.isNotEmpty())
    {
        const bool longMsg = message.length() > 70;   // e.g. the server's "already in use on <computer>" message
        g.setFont (Fonts::led (longMsg ? 11.5f : 13.0f, 0.04f));
        g.setColour (messageIsError ? Pal::warn : Pal::accent);
        g.drawFittedText (message, juce::Rectangle<int> ((int) x, (int) c.getBottom() - (longMsg ? 93 : 86), (int) w, longMsg ? 30 : 18),
                          juce::Justification::centredLeft, longMsg ? 2 : 1);
    }
}
// ── ParamKey ──────────────────────────────────────────────────────────────────
ParamKey::ParamKey (juce::RangedAudioParameter& p, const juce::String& label)
    : juce::TextButton (label), attachment (p, [this] (float v) { value = v > 0.5f; })
{
    attachment.sendInitialUpdate();
}

void ParamKey::clicked()
{
    if (locked) { if (onLockedClick) onLockedClick(); return; }
    attachment.setValueAsCompleteGesture (value ? 0.0f : 1.0f);
    value = ! value;
    showValue (value);
}

void ParamKey::showValue (bool on)
{
    if (getToggleState() != on) setToggleState (on, juce::dontSendNotification);
    if ((bool) getProperties().getWithDefault ("lockedOn", false) != (locked && on))
    {
        getProperties().set ("lockedOn", locked && on);
        repaint();
    }
}

void ParamKey::setLocked (bool l)
{
    if (locked == l) return;
    locked = l;
    getProperties().set ("locked", l);
    setMouseCursor (l ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

// ── Formatting ────────────────────────────────────────────────────────────────
static const juce::String dot = juce::String::fromUTF8 (" \xc2\xb7 ");
static const juce::String ellipsis = juce::String::fromUTF8 ("\xe2\x80\xa6");
static juce::String bpmText (double bpm)
{
    if (bpm <= 0.0) return "--";
    return std::abs (bpm - std::round (bpm)) < 0.05 ? juce::String (juce::roundToInt (bpm)) : juce::String (bpm, 1);
}
// Camelot wheel position (0..11, 8A/8B at the top) of a key.
static int wheelPos (int root, bool minor)
{
    if (root < 0) return -1;
    return (keymath::wrap12 (7 * (root - (minor ? 9 : 0))) + 7) % 12;   // = Camelot number - 1
}
static float wheelAngle (int pos) { return juce::MathConstants<float>::twoPi * (float) (pos - 7) / 12.0f; }   // 8 at the top

// ── FinderView (hero screen) ─────────────────────────────────────────────────
void FinderView::tick (bool up)
{
    upgraded = up;
    const auto& src = learning ? proc.getListening (AutoFindAudioProcessor::trackTarget) : track;
    float mx = 0.0f;
    for (float v : src.prob) mx = juce::jmax (mx, v);
    for (int k = 0; k < 24; ++k)
    {
        const float t = mx > 0.0f ? src.prob[(size_t) k] / mx : 0.0f;
        prob[(size_t) k] += (t - prob[(size_t) k]) * 0.12f;
    }
    for (int i = 0; i < 12; ++i) chroma[(size_t) i] += (src.chroma[(size_t) i] - chroma[(size_t) i]) * 0.12f;
    conf += ((track.valid() ? track.confidence : src.confidence) - conf) * 0.1f;
    const float s = eff.plan.valid ? (float) eff.plan.total : 0.0f;
    shiftShown += (s - shiftShown) * 0.15f;
    if (std::abs (s - shiftShown) < 0.01f) shiftShown = s;
    shiftMix = proc.uiShiftMix.load();
    const float lv = juce::jmin (1.0f, proc.uiInPeak.load());
    level += (lv - level) * 0.3f;
    phase += 1.0 / 30.0;
    repaint();
}

juce::String FinderView::getTooltip()
{
    const auto p = getMouseXYRelative();
    if (trackArea().contains (p))
        if (altArea().contains (p) && track.altRoot >= 0 && ! track.isHit)
            return "AutoFind's second guess. Sounds off? Try the other key: click to use it.";
        if (track.isHit && p.y < 112) return "The hit's note (its pitch, not a key). It moves to the nearest good note of the song key. Click to set it by hand.";
        return p.y < 100 ? "The track's key (and how sure AutoFind is). Click to set it by hand if it's wrong."
                         : "The track's tempo. Shown only: AutoFind changes the key, not the speed.";
    if (songArea().contains (p))
        return "The song's key (pick it below) and the shift that moves the track into it. A relative key (same notes) counts as a match.";
    return "Key wheel: the brighter a key, the more the track sounds like it. Neighbours are a fifth apart; inner ring = minor, outer = major.";
}

void FinderView::mouseDown (const juce::MouseEvent& e)
{
    if (altArea().contains (e.getPosition()) && track.altRoot >= 0 && ! track.isHit && ! track.manual) { if (onAltClick) onAltClick(); return; }
    if (trackArea().contains (e.getPosition()) && e.y < 100 && onTrackKeyClick) onTrackKeyClick();
}

void FinderView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    drawScreen (g, area);
    const auto A = Pal::accent;
    const auto shown = learning ? proc.getListening (AutoFindAudioProcessor::trackTarget) : track;

    // ── TRACK (left) ──
    {
        auto r = area.withWidth (300.0f).reduced (22.0f, 14.0f);
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, "TRACK", r.withHeight (16.0f), juce::Justification::centredLeft, A.withAlpha (0.75f));
        juce::String st = track.manual ? "SET BY HAND" : track.valid() ? (track.isHit ? "PITCH OF THE HITS" : "LEARNED") : "NOT LEARNED YET";
        if (learning) st = heard ? "LISTENING " + juce::String (juce::roundToInt (learnProgress * 100.0f)) + "%" : "PRESS PLAY";
        g.setFont (Fonts::led (10.5f, 0.08f));
        glowText (g, st, r.withHeight (16.0f), juce::Justification::centredRight, A.withAlpha (learning ? 0.9f : 0.5f));

        const bool has = track.valid();
        auto nameOf = [] (const AutoFindAudioProcessor::Found& f)
        {
            if (f.isHit) return keymath::noteName (f.root, true) + (f.hitMidi >= 0 ? juce::String ((int) std::floor (std::round (f.hitMidi) / 12.0) - 1) : juce::String());
            return keymath::keyName (f.root, f.minor);
        };
        const auto key = has ? nameOf (track) : (learning && shown.valid() ? nameOf (shown) : juce::String ("--"));
        float fs = 38.0f;
        while (fs > 22.0f && textWidth (Fonts::led (fs, 0.02f), key) > r.getWidth()) fs -= 1.0f;
        g.setFont (Fonts::led (fs, 0.02f));
        auto keyR = juce::Rectangle<float> (r.getX(), r.getY() + 20.0f, r.getWidth(), 46.0f);
        if (keyR.contains (getMouseXYRelative().toFloat()) && isMouseOver()) { g.setColour (A.withAlpha (0.08f)); g.fillRoundedRectangle (keyR.expanded (6.0f, 0.0f), 4.0f); }
        glowText (g, key, keyR, juce::Justification::centredLeft, A.withAlpha (has ? 1.0f : 0.45f));

        // Camelot + how sure (a bar that fills smoothly)
        const auto k2 = has ? track : shown;
        auto row = juce::Rectangle<float> (r.getX(), r.getY() + 70.0f, r.getWidth(), 16.0f);
        g.setFont (Fonts::led (12.0f, 0.08f));
        juce::String cam = k2.valid() ? (k2.isHit ? juce::String ("HIT") : keymath::camelot (k2.root, k2.minor)) : juce::String ("--");
        glowText (g, cam, row.withWidth (40.0f), juce::Justification::centredLeft, A.withAlpha (0.8f));
        const float sure = juce::jlimit (0.0f, 1.0f, conf);
        g.setFont (Fonts::led (10.5f, 0.08f));
        const juce::String sureTxt = track.manual ? juce::String ("YOUR CHOICE") : sure < 0.35f && k2.valid() ? "NOT SURE" : "SURE";
        glowText (g, sureTxt, row.withTrimmedLeft (44.0f).withWidth (80.0f), juce::Justification::centredLeft, A.withAlpha (0.6f));
        auto bar = juce::Rectangle<float> (r.getX() + 130.0f, row.getCentreY() - 2.0f, r.getWidth() - 170.0f, 4.0f);
        g.setColour (A.withAlpha (0.12f)); g.fillRoundedRectangle (bar, 2.0f);
        g.setColour (A.withAlpha (track.manual ? 0.4f : 0.95f)); g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (track.manual ? 1.0f : sure)), 2.0f);
        g.setFont (Fonts::led (11.0f, 0.04f));
        glowText (g, track.manual ? juce::String() : juce::String (juce::roundToInt (sure * 100.0f)) + "%", row, juce::Justification::centredRight, A.withAlpha (0.8f));

        // TWO GUESSES: the runner-up key (another pair), one click to use it. Lit up when it's nearly as likely.
        if (k2.valid() && ! k2.isHit && ! track.manual && k2.altRoot >= 0)
        {
            auto ar = altArea().toFloat();
            const float scale = k2.pairSure > 0 ? juce::jlimit (0.0f, 1.0f, k2.confidence / k2.pairSure) : 0.0f;
            const float altPct = juce::jlimit (0.0f, 1.0f, k2.altSure * scale);
            const bool closeCall = k2.close();
            const bool over = isMouseOver() && ar.contains (getMouseXYRelative().toFloat());
            if (closeCall || over)
            {
                g.setColour (A.withAlpha (closeCall ? 0.16f : 0.08f)); g.fillRoundedRectangle (ar.expanded (4.0f, 2.0f), 3.0f);
                if (closeCall) { g.setColour (A.withAlpha (0.6f)); g.drawRoundedRectangle (ar.expanded (4.0f, 2.0f), 3.0f, 1.0f); }
            }
            g.setFont (Fonts::led (12.0f, 0.06f));
            glowText (g, "OR " + keymath::keyName (k2.altRoot, k2.altMinor), ar.withWidth (126.0f), juce::Justification::centredLeft, A.withAlpha (closeCall ? 1.0f : 0.6f));
            auto abar = juce::Rectangle<float> (r.getX() + 130.0f, ar.getCentreY() - 2.0f, r.getWidth() - 170.0f, 4.0f);
            g.setColour (A.withAlpha (0.12f)); g.fillRoundedRectangle (abar, 2.0f);
            g.setColour (A.withAlpha (closeCall ? 0.95f : 0.5f)); g.fillRoundedRectangle (abar.withWidth (abar.getWidth() * altPct), 2.0f);
            g.setFont (Fonts::led (11.0f, 0.04f));
            glowText (g, closeCall ? "CHECK" : juce::String (juce::roundToInt (altPct * 100.0f)) + "%", ar.withX (r.getX()).withWidth (r.getWidth()), juce::Justification::centredRight, A.withAlpha (closeCall ? 1.0f : 0.6f));
        }

        // Tempo
        auto t = juce::Rectangle<float> (r.getX(), r.getY() + 116.0f, r.getWidth(), 16.0f);
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, "TEMPO", t, juce::Justification::centredLeft, A.withAlpha (0.75f));
        const double tb = has ? track.bpm : shown.bpm;
        g.setFont (Fonts::led (28.0f, 0.02f));
        auto tv = t.translated (0, 18.0f).withHeight (32.0f);
        glowText (g, bpmText (tb), tv, juce::Justification::centredLeft, A.withAlpha (tb > 0 ? 1.0f : 0.45f));
        g.setFont (Fonts::led (12.0f, 0.08f));
        glowText (g, "BPM", tv.withTrimmedLeft (textWidth (Fonts::led (28.0f, 0.02f), bpmText (tb)) + 8.0f).withTrimmedTop (10.0f), juce::Justification::centredLeft, A.withAlpha (0.7f));
        juce::String rel;
        if (tb > 0 && hostBpm > 0)
        {
            const double q = tb / hostBpm;
            if (std::abs (q - 1.0) < 0.02) rel = "SAME AS THE SONG";
            else if (std::abs (q - 0.5) < 0.01) rel = "HALF THE SONG TEMPO";
            else if (std::abs (q - 2.0) < 0.04) rel = "DOUBLE THE SONG TEMPO";
            else rel = "SONG IS " + bpmText (hostBpm) + " BPM";
        }
        else if (hostBpm > 0) rel = "SONG IS " + bpmText (hostBpm) + " BPM";
        g.setFont (Fonts::led (10.5f, 0.06f));
        glowText (g, rel, t.translated (0, 52.0f), juce::Justification::centredLeft, A.withAlpha (0.6f));

        // Input level: moves with the track
        auto lv = juce::Rectangle<float> (r.getX(), r.getBottom() - 26.0f, r.getWidth(), 4.0f);
        g.setFont (Fonts::led (10.0f, 0.1f));
        glowText (g, "IN", lv.translated (0, -14.0f).withHeight (12.0f), juce::Justification::centredLeft, A.withAlpha (0.5f));
        g.setColour (A.withAlpha (0.1f)); g.fillRoundedRectangle (lv, 2.0f);
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        g.setColour (A.withAlpha (0.85f)); g.fillRoundedRectangle (lv.withWidth (lv.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 2.0f);
    }

    // ── Key wheel (centre) ──
    {
        auto wa = wheelArea().toFloat();
        const float R = juce::jmin (wa.getWidth() * 0.5f - 8.0f, wa.getHeight() * 0.5f - 22.0f);
        const juce::Point<float> c (wa.getCentreX(), wa.getY() + R + 12.0f);
        const float seg = juce::MathConstants<float>::twoPi / 12.0f;
        const float rOut = R, rMid = R * 0.77f, rIn = R * 0.55f;
        auto segPath = [&] (int pos, float r0, float r1)
        {
            juce::Path p;
            const float a = wheelAngle (pos);
            p.addPieSegment (c.x - r1, c.y - r1, 2 * r1, 2 * r1, a - seg * 0.5f + 0.02f, a + seg * 0.5f - 0.02f, r0 / r1);
            return p;
        };
        for (int minor = 0; minor < 2; ++minor)
            for (int root = 0; root < 12; ++root)
            {
                const int pos = wheelPos (root, minor == 1);
                const float pr = prob[(size_t) (root + 12 * minor)];
                const auto p = segPath (pos, minor ? rIn : rMid + 2.0f, minor ? rMid - 2.0f : rOut);
                g.setColour (A.withAlpha (0.05f + 0.6f * std::sqrt (juce::jmax (0.0f, pr))));
                g.fillPath (p);
                g.setColour (A.withAlpha (0.18f));
                g.strokePath (p, juce::PathStrokeType (0.8f));
            }
        // Camelot numbers + names on the outer ring
        g.setFont (Fonts::led (9.5f, 0.0f));
        for (int pos = 0; pos < 12; ++pos)
        {
            const float a = wheelAngle (pos);
            for (int minor = 0; minor < 2; ++minor)
            {
                const float rr = minor ? (rIn + rMid) * 0.5f : (rMid + rOut) * 0.5f;
                const int root = minor ? keymath::wrap12 (9 + 7 * pos - 7 * 7) : keymath::wrap12 (7 * (pos - 7));
                const juce::Point<float> pt (c.x + std::sin (a) * rr, c.y - std::cos (a) * rr);
                const float pr = prob[(size_t) (root + 12 * minor)];
                g.setColour (pr > 0.6f ? juce::Colours::black.withAlpha (0.85f) : A.withAlpha (0.65f));
                g.drawText (keymath::shortKeyName (root, minor == 1), juce::Rectangle<float> (pt.x - 18.0f, pt.y - 6.0f, 36.0f, 12.0f), juce::Justification::centred);
            }
        }
        // Live chroma: a petal per note, at the note's place on the wheel
        {
            juce::Path petals;
            for (int pc = 0; pc < 12; ++pc)
            {
                const float a = wheelAngle (wheelPos (pc, false));
                const float len = rIn * 0.18f + rIn * 0.74f * juce::jlimit (0.0f, 1.0f, chroma[(size_t) pc]);
                const float w = 0.16f;
                petals.startNewSubPath (c);
                petals.lineTo (c.x + std::sin (a - w) * len * 0.55f, c.y - std::cos (a - w) * len * 0.55f);
                petals.lineTo (c.x + std::sin (a) * len, c.y - std::cos (a) * len);
                petals.lineTo (c.x + std::sin (a + w) * len * 0.55f, c.y - std::cos (a + w) * len * 0.55f);
                petals.closeSubPath();
            }
            g.setColour (A.withAlpha (0.22f)); g.fillPath (petals);
            g.setColour (A.withAlpha (0.7f)); g.strokePath (petals, juce::PathStrokeType (1.0f));
        }
        // Song key: white outline. Track key: accent outline.
        auto outline = [&] (int root, bool minor, juce::Colour col, float w)
        {
            if (root < 0) return;
            const auto p = segPath (wheelPos (root, minor), minor ? rIn : rMid + 2.0f, minor ? rMid - 2.0f : rOut);
            g.setColour (col.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (w * 3.0f));
            g.setColour (col); g.strokePath (p, juce::PathStrokeType (w));
        };
        if (songSet) outline (songRoot, songMinor, Pal::level, 1.6f);
        const auto& tk = track.valid() ? track : shown;
        if (tk.valid()) outline (tk.root, tk.minor, A, 2.0f);
        // The shift: an arc from the track key to where it lands, sweeping smoothly when it changes.
        if (track.isHit && eff.plan.valid && eff.plan.total != 0)
            outline (eff.plan.targetRoot, false, A.withAlpha (0.55f), 1.2f);   // a hit: where its note lands (no fifths arc)
        if (track.valid() && ! track.isHit && eff.plan.valid && std::abs (shiftShown) > 0.02f)
        {
            const float a0 = wheelAngle (wheelPos (track.root, track.minor));
            // Each semitone up = 7 steps round the wheel (mod 12): take the short way round to the target.
            int steps = keymath::wrap12 (7 * eff.plan.total); if (steps > 6) steps -= 12;
            const float frac = juce::jlimit (0.0f, 1.0f, std::abs (shiftShown) / juce::jmax (1.0f, (float) std::abs (eff.plan.total)));
            const float a1 = a0 + seg * steps * frac;
            const float rr = track.minor ? rIn - 6.0f : rOut + 6.0f;
            juce::Path arc; arc.addCentredArc (c.x, c.y, rr, rr, 0.0f, a0, a1, true);
            const bool live = eff.shifting && shiftMix > 0.5f;
            glowPath (g, arc, live ? A : A.withAlpha (0.45f), live ? 2.2f : 1.4f);
            const juce::Point<float> end (c.x + std::sin (a1) * rr, c.y - std::cos (a1) * rr);
            g.setColour (live ? A : A.withAlpha (0.5f)); g.fillEllipse (end.x - 4.0f, end.y - 4.0f, 8.0f, 8.0f);
            if (live)
            {
                // a pulse running along the arc while the sound is being shifted
                const float t = (float) std::fmod (phase * 0.8, 1.0);
                const float ap = a0 + (a1 - a0) * t;
                const juce::Point<float> pp (c.x + std::sin (ap) * rr, c.y - std::cos (ap) * rr);
                g.setColour (Pal::level.withAlpha (0.9f * (1.0f - t))); g.fillEllipse (pp.x - 3.0f, pp.y - 3.0f, 6.0f, 6.0f);
            }
        }
        // Centre: the shift in semitones
        {
            const juce::String big = eff.plan.valid ? (eff.plan.total > 0 ? "+" : "") + juce::String (eff.plan.total) : juce::String ("?");
            g.setColour (juce::Colours::black.withAlpha (0.65f));
            g.fillEllipse (c.x - rIn * 0.36f, c.y - rIn * 0.36f, rIn * 0.72f, rIn * 0.72f);
            g.setFont (Fonts::led (20.0f, 0.0f));
            glowText (g, big, juce::Rectangle<float> (c.x - 30.0f, c.y - 14.0f, 60.0f, 22.0f), juce::Justification::centred, A.withAlpha (eff.plan.valid ? 1.0f : 0.5f));
            g.setFont (Fonts::led (8.5f, 0.1f));
            glowText (g, "ST", juce::Rectangle<float> (c.x - 30.0f, c.y + 7.0f, 60.0f, 10.0f), juce::Justification::centred, A.withAlpha (0.6f));
        }
    }

    // ── SONG + SHIFT (right) ──
    {
        auto r = area.withTrimmedLeft (area.getWidth() - 300.0f).reduced (22.0f, 14.0f);
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, "SONG", r.withHeight (16.0f), juce::Justification::centredLeft, A.withAlpha (0.75f));
        g.setFont (Fonts::led (10.5f, 0.08f));
        const juce::String src = songLearning ? "LEARNING FROM SIDE CHAIN" : songSet ? "SONG KEY" : "PICK IT BELOW";
        glowText (g, src, r.withHeight (16.0f), juce::Justification::centredRight, A.withAlpha (songSet ? 0.5f : 0.9f));
        const auto key = songSet ? keymath::keyName (songRoot, songMinor) : juce::String ("--");
        float fs = 38.0f;
        while (fs > 22.0f && textWidth (Fonts::led (fs, 0.02f), key) > r.getWidth()) fs -= 1.0f;
        g.setFont (Fonts::led (fs, 0.02f));
        glowText (g, key, juce::Rectangle<float> (r.getX(), r.getY() + 20.0f, r.getWidth(), 46.0f), juce::Justification::centredLeft, A.withAlpha (songSet ? 1.0f : 0.45f));
        g.setFont (Fonts::led (12.0f, 0.08f));
        glowText (g, songSet ? keymath::camelot (songRoot, songMinor) : juce::String ("--"), juce::Rectangle<float> (r.getX(), r.getY() + 70.0f, 60.0f, 16.0f), juce::Justification::centredLeft, A.withAlpha (0.8f));

        auto t = juce::Rectangle<float> (r.getX(), r.getY() + 104.0f, r.getWidth(), 16.0f);
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, "SHIFT", t, juce::Justification::centredLeft, A.withAlpha (0.75f));
        const juce::String s = eff.plan.valid ? keymath::semisText (eff.plan.total) : juce::String ("--");
        g.setFont (Fonts::led (34.0f, 0.02f));
        const bool live = eff.shifting;
        glowText (g, s, t.translated (0, 18.0f).withHeight (38.0f), juce::Justification::centredLeft, A.withAlpha (live || (eff.plan.valid && eff.plan.total == 0) ? 1.0f : 0.55f));
        juce::String st;
        if (! eff.plan.valid) st = ! songSet ? "PICK THE SONG KEY" : "LEARN THE TRACK FIRST";
        else if (eff.samplePlaying) st = "SAMPLE PLAYING INSTEAD";
        else if (eff.plan.total == 0) st = eff.plan.relativeMatch ? "RELATIVE KEY: NO SHIFT" : "ALREADY IN KEY";
        else if (! eff.liveAllowed) st = "UPGRADE TO SHIFT LIVE";
        else if (! shiftOn) st = "LIVE SHIFT IS OFF";
        else st = "SHIFTING LIVE";
        g.setFont (Fonts::led (11.0f, 0.08f));
        glowText (g, st, t.translated (0, 60.0f), juce::Justification::centredLeft, (! eff.liveAllowed && eff.plan.valid && eff.plan.total != 0) ? Pal::warn : A.withAlpha (0.8f));
        if (eff.plan.valid && eff.plan.total != eff.plan.autoSemis)
        {
            g.setFont (Fonts::led (10.0f, 0.06f));
            glowText (g, "AUTO " + keymath::semisText (eff.plan.autoSemis) + " + NUDGE " + keymath::semisText (eff.plan.total - eff.plan.autoSemis),
                      t.translated (0, 78.0f), juce::Justification::centredLeft, A.withAlpha (0.55f));
        }
    }

    // ── The plan in words (bottom, centred) ──
    if (eff.plan.valid && track.valid())
    {
        g.setFont (Fonts::led (11.5f, 0.06f));
        glowText (g, track.isHit ? keymath::hitPlanText ("HIT", track.root, eff.plan, songRoot, songMinor) : keymath::planText (track.root, track.minor, songRoot, songMinor, eff.plan),
                  area.withTop (area.getBottom() - 24.0f).withTrimmedBottom (8.0f), juce::Justification::centred, A.withAlpha (0.85f));
    }
}

// ── SampleView ────────────────────────────────────────────────────────────────
juce::String SampleView::getTooltip()
{
    auto s = proc.getSample();
    if (s == nullptr) return "Drop a WAV, AIFF or FLAC here (or drag a region in from Logic). AutoFind reads its key and tempo.";
    const auto p = getMouseXYRelative();
    if (keyArea().contains (p)) return "The sample's key. Click to set it by hand.";
    if (bpmArea().contains (p)) return "The sample's tempo. Click to halve or double it if it's wrong.";
    return "The sample as it plays: in the song key, at the song tempo, in time with your bars.";
}

void SampleView::mouseDown (const juce::MouseEvent& e)
{
    if (proc.getSample() == nullptr) return;
    if (keyArea().contains (e.getPosition()) && onKeyClick) onKeyClick();
    else if (bpmArea().contains (e.getPosition()) && onBpmClick) onBpmClick();
}

void SampleView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    drawScreen (g, area);
    const auto A = Pal::accent;
    if (hover || receiving)
    {
        g.setColour (A.withAlpha (0.12f)); g.fillRoundedRectangle (area.reduced (2.0f), 5.0f);
        g.setColour (A); g.drawRoundedRectangle (area.reduced (1.5f), 5.0f, 1.5f);
    }
    auto s = proc.getSample();
    auto in = area.reduced (14.0f, 8.0f);
    if (receiving) { g.setFont (Fonts::led (13.0f, 0.06f)); glowText (g, "RECEIVING" + ellipsis, in, juce::Justification::centred, A); return; }
    if (s == nullptr)
    {
        g.setFont (Fonts::led (15.0f, 0.08f));
        glowText (g, hover ? "DROP IT" : "DROP A SAMPLE HERE", in.withTrimmedBottom (18.0f), juce::Justification::centred, A);
        g.setFont (Fonts::led (9.5f, 0.06f));
        glowText (g, "WAV" + dot + "AIFF" + dot + "FLAC" + dot + "LOGIC REGIONS", in.withTrimmedTop (30.0f), juce::Justification::centred, A.withAlpha (0.5f));
        if (message.isNotEmpty())
        {
            g.setFont (Fonts::led (9.5f, 0.04f));
            glowText (g, message, in.removeFromBottom (14.0f), juce::Justification::centred, messageIsError ? Pal::warn : A);
        }
        return;
    }
    g.setFont (Fonts::led (11.0f, 0.04f));
    g.setColour (A.withAlpha (0.65f));
    g.drawText (s->name.toUpperCase(), in.withHeight (14.0f), juce::Justification::centredLeft, true);
    if (proc.isAnalysingSample() || s->bpm <= 0.0)
    {
        g.setFont (Fonts::led (12.0f, 0.06f));
        glowText (g, "READING KEY + TEMPO" + ellipsis, in.withTrimmedTop (20.0f).withHeight (18.0f), juce::Justification::centredLeft, A);
        return;
    }
    const auto mouse = getMouseXYRelative();
    const auto ka = keyArea().toFloat(), ba = bpmArea().toFloat();
    if (isMouseOver() && ka.contains (mouse.toFloat())) { g.setColour (A.withAlpha (0.1f)); g.fillRoundedRectangle (ka, 3.0f); }
    if (isMouseOver() && ba.contains (mouse.toFloat())) { g.setColour (A.withAlpha (0.1f)); g.fillRoundedRectangle (ba, 3.0f); }
    g.setFont (Fonts::led (14.0f, 0.04f));
    const juce::String what = s->kind != 0 ? AutoFindAudioProcessor::hitWord (s->name) + " AT " + keymath::noteName (s->root, true) : keymath::keyName (s->root, s->minor);
    glowText (g, what + (s->keyManual ? "*" : ""), ka.reduced (3.0f, 0.0f), juce::Justification::centredLeft, A);
    g.setFont (Fonts::led (11.0f, 0.02f));
    const juce::String right = s->kind == 1 ? juce::String ("ONE-SHOT") : bpmText (s->bpm) + " BPM" + dot + juce::String (s->bars) + (s->bars == 1 ? " BAR" : " BARS");
    glowText (g, right, ba.reduced (3.0f, 0.0f), juce::Justification::centredRight, A);
    if (s->keyFromName && ! s->keyManual)
    {
        g.setFont (Fonts::led (9.0f, 0.06f));
        glowText (g, "FROM FILE NAME", in.withHeight (14.0f), juce::Justification::centredRight, A.withAlpha (0.55f));
    }

    auto l = proc.getLoop();
    juce::String plays;
    if (l != nullptr)
        plays = l->oneShot ? juce::String::fromUTF8 ("\xe2\x86\x92 ") + keymath::noteInKey (l->targetRoot, juce::roundToInt (proc.apvts.getRawParameterValue ("songRoot")->load()), proc.apvts.getRawParameterValue ("songMode")->load() > 0.5f) + dot + keymath::semisText (juce::roundToInt (l->semis)) + dot + "DRAG IT OUT"
              : juce::String::fromUTF8 ("\xe2\x86\x92 ") + (l->targetRoot >= 0 ? keymath::keyName (l->targetRoot, l->targetMinor) : juce::String ("SAME KEY"))
              + dot + bpmText (l->playBpm) + " BPM" + (l->playBpm < l->hostBpm * 0.75 ? " (HALF)" : l->playBpm > l->hostBpm * 1.5 ? " (DOUBLE)" : "")
              + dot + keymath::semisText (juce::roundToInt (l->semis));
    else plays = proc.isRendering() ? "SHIFTING + STRETCHING" + ellipsis : juce::String();
    g.setFont (Fonts::led (10.5f, 0.04f));
    glowText (g, plays, in.withTrimmedTop (40.0f).withHeight (14.0f), juce::Justification::centredLeft, A.withAlpha (0.8f));

    // The loop (what plays), with the playhead.
    auto wr = in.withTrimmedTop (58.0f);
    const auto& wave = l != nullptr ? l->wave : s->wave;
    if (! wave.empty())
    {
        juce::Path p;
        const float mid = wr.getCentreY(), hh = wr.getHeight() * 0.5f;
        const int N = (int) wave.size();
        for (int i = 0; i < N; ++i)
        {
            const float x = wr.getX() + wr.getWidth() * (float) i / (float) (N - 1);
            const float v = wave[(size_t) i] * hh;
            p.addRectangle (x, mid - v, juce::jmax (0.8f, wr.getWidth() / N - 0.2f), juce::jmax (0.6f, 2 * v));
        }
        g.setColour (A.withAlpha (l != nullptr ? 0.55f : 0.25f)); g.fillPath (p);
        const float pos = proc.uiLoopPos.load();
        if (pos >= 0.0f)
        {
            const float x = wr.getX() + wr.getWidth() * pos;
            g.setColour (A.withAlpha (0.25f)); g.fillRect (wr.getX(), wr.getY(), x - wr.getX(), wr.getHeight());
            g.setColour (Pal::level); g.fillRect (x - 0.75f, wr.getY() - 2.0f, 1.5f, wr.getHeight() + 4.0f);
        }
        // bar lines
        if (l != nullptr && l->bars > 1)
        {
            g.setColour (A.withAlpha (0.25f));
            for (int b = 1; b < l->bars; ++b) g.fillRect (wr.getX() + wr.getWidth() * b / l->bars, wr.getY(), 1.0f, wr.getHeight());
        }
    }
    if (message.isNotEmpty())
    {
        g.setColour (juce::Colours::black.withAlpha (0.7f)); g.fillRect (in.withTop (in.getBottom() - 15.0f));
        g.setFont (Fonts::led (9.5f, 0.04f));
        glowText (g, message, in.withTop (in.getBottom() - 14.0f), juce::Justification::centred, messageIsError ? Pal::warn : A);
    }
}

// ── DRAG WAV OUT ─────────────────────────────────────────────────────────────
void DragOutHandle::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (3.0f);
    const bool over = isMouseOver();
    const bool ready = proc.getLoop() != nullptr;
    g.setColour (juce::Colours::black); g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 6.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (over ? 0xff34353a : 0xff2e2f33), 0, r.getY(), juce::Colour (0xff1c1d20), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colour (0xff050506)); g.drawRoundedRectangle (r, 6.0f, 1.0f);
    // grip dots
    g.setColour ((ready && ! locked ? Pal::accent : Pal::lampOff).withAlpha (0.9f));
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 2; ++j) g.fillEllipse (r.getX() + 10.0f + j * 5.0f, r.getCentreY() - 7.0f + i * 6.0f, 2.6f, 2.6f);
    g.setFont (Fonts::silkSemi (12.5f, 0.12f));
    g.setColour (Pal::silkMid.withAlpha (ready ? 1.0f : 0.5f));
    g.drawText ("DRAG WAV OUT", r.withTrimmedLeft (22.0f), juce::Justification::centred);
    if (locked) padlock (g, { r.getRight() - 14.0f, r.getY() + 5.0f, 8.0f, 10.0f }, Pal::silkLo);
}

void DragOutHandle::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged || e.getDistanceFromDragStart() < 6) return;
    dragged = true;
    if (locked) { if (onLockedClick) onLockedClick(); return; }
    juce::String err;
    const auto f = proc.exportLoop (err);
    if (f == juce::File()) { if (onMessage) onMessage (err, true); return; }
    if (onMessage) onMessage ("DROP IT ON A TRACK" + dot + "ALSO SAVED IN MUSIC/99HERTZ/AUTOFIND", false);
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
}

void DragOutHandle::mouseUp (const juce::MouseEvent&)
{
    if (dragged) return;
    if (locked) { if (onLockedClick) onLockedClick(); return; }
    juce::String err;
    const auto f = proc.exportLoop (err);
    if (f == juce::File()) { if (onMessage) onMessage (err, true); return; }
    if (onMessage) onMessage ("SAVED: MUSIC/99HERTZ/AUTOFIND/" + f.getFileName().toUpperCase(), false);
   #if ! AUTOFIND_TEST
    f.revealToUser();
   #endif
}

// ── Editor ────────────────────────────────────────────────────────────────────
static juce::RangedAudioParameter& P (AutoFindAudioProcessor& p, const char* id) { return *p.apvts.getParameter (id); }

static constexpr int W = 1000, H = 660, padX = 44;

AutoFindAudioProcessorEditor::AutoFindAudioProcessorEditor (AutoFindAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), finder (p),
      shiftKey (P (p, "shift"), "LIVE SHIFT"), relativeKey (P (p, "relative"), "RELATIVE"),
      voiceKey (P (p, "voice"), "VOCAL"), playKey (P (p, "play"), "PLAY"),
      sampleView (p), dragOut (p), proPanel (p)
{
    laf.reset (new HardwareLookAndFeel());
    setLookAndFeel (laf.get());

   #if JucePlugin_Build_Standalone
    if (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        if (auto* holder = juce::StandalonePluginHolder::getInstance())
            holder->getMuteInputValue().setValue (false);
   #endif

    learnButton.setTooltip ("Listen to the track again: press, then play the track. AutoFind finds its key and tempo (about 20 seconds). Press again to stop early.");
    learnButton.onClick = [this] { proc.requestLearn (AutoFindAudioProcessor::trackTarget); };
    addAndMakeVisible (learnButton);
    addAndMakeVisible (finder);
    finder.onTrackKeyClick = [this] { showTrackKeyMenu(); };
    finder.onAltClick = [this]
    {
        const auto f = proc.getFound (AutoFindAudioProcessor::trackTarget);
        if (f.altRoot >= 0) { proc.setTrackKeyByHand (f.altRoot, f.altMinor); say ("USING " + keymath::keyName (f.altRoot, f.altMinor) + dot + "CLICK THE KEY TO GO BACK"); }
    };

    for (int i = 0; i < 12; ++i)
    {
        auto* b = noteKeys.add (new juce::TextButton (keymath::noteName (i, true)));
        b->onClick = [this, i] { proc.setSongKey (i, proc.apvts.getRawParameterValue ("songMode")->load() > 0.5f); };
        b->setTooltip ("Set the song key to " + keymath::noteName (i, false) + " (major or minor: the keys below)");
        addAndMakeVisible (b);
    }
    minorKey.onClick = [this] { proc.setSongKey (juce::roundToInt (proc.apvts.getRawParameterValue ("songRoot")->load()), true); };
    majorKey.onClick = [this] { proc.setSongKey (juce::roundToInt (proc.apvts.getRawParameterValue ("songRoot")->load()), false); };
    minorKey.setTooltip ("The song is in a minor key");
    majorKey.setTooltip ("The song is in a major key");
    songLearnKey.setTooltip ("Learn the song key from the side chain: send your music bus (or a reference) to AutoFind's side chain, press this, then play the song.");
    songLearnKey.onClick = [this]
    {
        if (! afind::gate::songLearnAllowed (proc.upgraded.load())) { openPro ("LEARNING THE SONG KEY IS PART OF THE UPGRADE"); return; }
        if (! proc.sidechainConnected() && ! proc.isLearning (AutoFindAudioProcessor::songTarget))
            say ("NO SIDE CHAIN: PICK ONE AT THE TOP OF THE PLUGIN", true);
        proc.requestLearn (AutoFindAudioProcessor::songTarget);
    };
    for (auto* b : { &minorKey, &majorKey, &songLearnKey }) addAndMakeVisible (b);

    shiftKey.setTooltip ("Pitch-shift the track into the song key as it plays (off = AutoFind only shows the shift)");
    shiftKey.onLockedClick = [this] { openPro ("LIVE SHIFT IS PART OF THE UPGRADE"); };
    relativeKey.setTooltip ("On: a minor track in a major song (or the other way round) moves to the song's relative key, which uses the same notes. Off: it moves onto the song's root note.");
    voiceKey.setTooltip ("Vocal mode: keeps a voice sounding like the same person when it's shifted (no chipmunk or giant). Turn it on for vocals.");
    playKey.setTooltip ("Play the dropped sample (in the song key and tempo, in time with your bars) instead of the track");
    playKey.onLockedClick = [this] { openPro ("PLAYING SAMPLES IN KEY IS PART OF THE UPGRADE"); };
    for (auto* k : { &shiftKey, &relativeKey, &voiceKey, &playKey }) addAndMakeVisible (k);

    nudge.setSliderStyle (juce::Slider::RotaryVerticalDrag);
    nudge.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    nudge.setRotaryParameters (dialStart, dialEnd, true);
    nudge.setDoubleClickReturnValue (true, 0.0);
    nudge.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    nudge.getProperties().set ("steps", 2 * afind::maxNudge + 1);
    nudge.setMouseDragSensitivity (300);
    nudge.setTooltip ("Nudge: semitones added to (or taken off) the automatic shift. Double-click for 0.");
    addAndMakeVisible (nudge);
    nudgeAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "nudge", nudge);

    addAndMakeVisible (sampleView);
    sampleView.onKeyClick = [this] { showSampleKeyMenu(); };
    sampleView.onBpmClick = [this] { showSampleBpmMenu(); };
    dragOut.setTooltip ("Drag the shifted, stretched loop onto a track. Click to save it to Music/99Hertz/AutoFind.");
    dragOut.onLockedClick = [this] { openPro ("DRAG WAV OUT IS PART OF THE UPGRADE"); };
    dragOut.onMessage = [this] (const juce::String& m, bool err) { sampleView.message = m; sampleView.messageIsError = err; say (m, err); };
    addAndMakeVisible (dragOut);
    ejectKey.setTooltip ("Remove the sample: the track plays again");
    ejectKey.onClick = [this] { proc.ejectSample(); sampleView.message = {}; };
    addAndMakeVisible (ejectKey);

    licenceButton.getProperties().set ("pill", true);
    licenceButton.onClick = [this] { openPro ({}); };
    licenceButton.setTooltip ("Free: finds the key and tempo and shows the shift. The upgrade shifts live, plays dropped samples in key and exports them.");
    addAndMakeVisible (licenceButton);
    proPanel.onLicenceChanged = [this] { updateLocks(); repaint(); };

    addChildComponent (proPanel);   // last, so it sits on top
    setSize (W, H);
    updateLocks();
    timerCallback();
    startTimerHz (30);
}

AutoFindAudioProcessorEditor::~AutoFindAudioProcessorEditor()
{
    promisedrop::detach (*this);
    setLookAndFeel (nullptr);
}

void AutoFindAudioProcessorEditor::parentHierarchyChanged()
{
    juce::Component::SafePointer<AutoFindAudioProcessorEditor> safe (this);
    promisedrop::Handlers h;
    h.onHover = [safe] (bool on) { if (safe != nullptr) { safe->sampleView.hover = on; safe->sampleView.repaint(); } };
    h.onReceiving = [safe] { if (safe != nullptr) { safe->sampleView.receiving = true; safe->sampleView.repaint(); } };
    h.onFile = [safe] (const juce::File& f) { if (safe != nullptr) { safe->sampleView.receiving = false; safe->loadFile (f); } };
    h.onError = [safe] (const juce::String& e) { if (safe != nullptr) { safe->sampleView.receiving = false; safe->say (e.toUpperCase(), true); } };
    promisedrop::attach (*this, h);
}

bool AutoFindAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;caf;ogg")) return true;
    return false;
}

void AutoFindAudioProcessorEditor::filesDropped (const juce::StringArray& files, int, int)
{
    sampleView.hover = false;
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;caf;ogg")) { loadFile (juce::File (f)); return; }
}

void AutoFindAudioProcessorEditor::loadFile (const juce::File& f)
{
    juce::String err;
    sampleView.message = {};
    if (! proc.loadSample (f, err)) { sampleView.message = err; sampleView.messageIsError = true; say (err, true); }
    else if (! afind::gate::samplePlayAllowed (proc.upgraded.load())) say ("READING ITS KEY + TEMPO. PLAYING IT IN KEY IS PART OF THE UPGRADE");
    sampleView.repaint();
}

static void addKeyItems (juce::PopupMenu& m, int currentRoot, bool currentMinor)
{
    for (int minor = 1; minor >= 0; --minor)
    {
        m.addSectionHeader (minor ? "MINOR" : "MAJOR");
        for (int pos = 0; pos < 12; ++pos)
        {
            // circle-of-fifths order (Camelot 1..12) so neighbours are related keys
            const int root = minor ? keymath::wrap12 (8 + 7 * pos) : keymath::wrap12 (11 + 7 * pos);
            m.addItem (1 + root + 12 * minor, keymath::keyName (root, minor == 1) + "   " + keymath::camelot (root, minor == 1), true,
                       root == currentRoot && (minor == 1) == currentMinor);
        }
        if (minor) m.addColumnBreak();
    }
}

void AutoFindAudioProcessorEditor::showTrackKeyMenu (bool forTest)
{
    const auto f = proc.getFound (AutoFindAudioProcessor::trackTarget);
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    if (f.manual) m.addItem (100, "USE WHAT AUTOFIND HEARD");
    if (f.isHit)
    {
        m.addSectionHeader ("THE HIT'S NOTE");
        for (int i = 0; i < 12; ++i) m.addItem (1 + i, keymath::noteName (i, true), true, i == f.root);
        m.addSeparator();
        m.addItem (200, "HITS GO TO ANY NOTE OF THE SCALE (NOT JUST THE MAIN NOTES)", true, proc.apvts.getRawParameterValue ("anyNote")->load() > 0.5f);
    }
    else addKeyItems (m, f.root, f.minor);
    if (forTest) return;
    juce::Component::SafePointer<AutoFindAudioProcessorEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&finder).withTargetScreenArea (finder.localAreaToGlobal (finder.trackArea().withHeight (100))),
                     [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 100) safe->proc.setTrackKeyByHand (-1, false);
        else if (r == 200) { auto* p = safe->proc.apvts.getParameter ("anyNote"); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f); }
        else safe->proc.setTrackKeyByHand ((r - 1) % 12, r > 12);
    });
}

void AutoFindAudioProcessorEditor::showSampleKeyMenu()
{
    auto s = proc.getSample();
    if (s == nullptr) return;
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    if (s->keyManual) m.addItem (100, "USE WHAT AUTOFIND FOUND");
    addKeyItems (m, s->root, s->minor);
    juce::Component::SafePointer<AutoFindAudioProcessorEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sampleView), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 100) safe->proc.setSampleKeyByHand (-1, false);
        else safe->proc.setSampleKeyByHand ((r - 1) % 12, r > 12);
    });
}

void AutoFindAudioProcessorEditor::showSampleBpmMenu()
{
    auto s = proc.getSample();
    if (s == nullptr) return;
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    m.addSectionHeader ("SAMPLE TEMPO");
    m.addItem (1, "HALF: " + bpmText (s->bpm / 2) + " BPM", s->bpm / 2 >= 40);
    m.addItem (2, "DOUBLE: " + bpmText (s->bpm * 2) + " BPM", s->bpm * 2 <= 300);
    if (proc.uiHostBpm.load() > 0) m.addItem (3, "SAME AS THE SONG: " + bpmText (proc.uiHostBpm.load()) + " BPM");
    juce::Component::SafePointer<AutoFindAudioProcessorEditor> safe (this);
    const double bpm = s->bpm;
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sampleView), [safe, bpm] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 1) safe->proc.setSampleBpm (bpm / 2);
        if (r == 2) safe->proc.setSampleBpm (bpm * 2);
        if (r == 3) safe->proc.setSampleBpm (safe->proc.uiHostBpm.load());
    });
}

void AutoFindAudioProcessorEditor::resized()
{
    ledArea = { 300, 30, 420, 66 };
    learnButton.setBounds (W - padX - 120, 36, 120, 54);
    finder.setBounds (padX, 118, W - 2 * padX, 270);

    secSong   = { padX, 406, 430, 234 };
    secShift  = { 498, 406, 196, 234 };
    secSample = { 712, 406, W - padX - 712, 234 };

    const int kw = (secSong.getWidth() - 5 * 8) / 6;
    for (int i = 0; i < 12; ++i)
        noteKeys[i]->setBounds (secSong.getX() + (i % 6) * (kw + 8), 440 + (i / 6) * 48, kw, 44);
    minorKey.setBounds (secSong.getX(), 540, 92, 44);
    majorKey.setBounds (secSong.getX() + 100, 540, 92, 44);
    songLearnKey.setBounds (secSong.getX() + 214, 540, secSong.getWidth() - 214, 44);

    shiftKey.setBounds (secShift.getX(), 440, secShift.getWidth(), 48);
    nudge.setBounds (secShift.getX() + 10, 510, 58, 58);
    relativeKey.setBounds (secShift.getX() + 86, 498, secShift.getWidth() - 86, 42);
    voiceKey.setBounds (secShift.getX() + 86, 546, secShift.getWidth() - 86, 42);

    sampleView.setBounds (secSample.getX(), 440, secSample.getWidth(), 124);
    playKey.setBounds (secSample.getX(), 572, 64, 44);
    dragOut.setBounds (secSample.getX() + 70, 572, secSample.getWidth() - 70 - 62, 44);
    ejectKey.setBounds (secSample.getRight() - 56, 572, 56, 44);

    proPanel.setBounds (getLocalBounds());
    renderBackground();
    updateLocks();
}

void AutoFindAudioProcessorEditor::renderBackground()
{
    const float sc = 2.0f;
    background = juce::Image (juce::Image::ARGB, (int) (W * sc), (int) (H * sc), true);
    juce::Graphics g (background);
    g.addTransform (juce::AffineTransform::scale (sc));

    auto panel = juce::Rectangle<float> (0, 0, (float) W, (float) H);
    g.setColour (juce::Colour (0xff0a0a0b)); g.fillAll();
    g.setGradientFill (juce::ColourGradient (Pal::panelTop, 0, 0, Pal::panelBot, 0, (float) H, false));
    g.fillRoundedRectangle (panel, 10.0f);
    g.setColour (juce::Colours::white.withAlpha (0.022f));
    for (int x = 0; x < W; x += 3) g.fillRect ((float) x, 0.0f, 1.0f, (float) H);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.drawLine (10.0f, 0.5f, W - 10.0f, 0.5f, 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawLine (10.0f, H - 1.0f, W - 10.0f, H - 1.0f, 2.0f);

    drawScrew (g, { 19.0f, 19.0f }, 0.49f);
    drawScrew (g, { W - 19.0f, 19.0f }, -0.91f);
    drawScrew (g, { 19.0f, H - 19.0f }, 1.29f);
    drawScrew (g, { W - 19.0f, H - 19.0f }, -0.21f);

    g.setFont (Fonts::silkSemi (12.0f, 0.34f));
    g.setColour (juce::Colour (0xffa9adb3));
    g.drawText ("99HERTZ", padX, 34, 240, 16, juce::Justification::centredLeft);
    const auto logo = Fonts::silkBold (31.0f, 0.06f);
    g.setFont (logo);
    g.setColour (Pal::silk);
    g.drawText ("AUTO", padX, 50, 240, 36, juce::Justification::centredLeft);
    g.setColour (Pal::accent);
    g.drawText ("FIND", padX + (int) textWidth (logo, "AUTO") + 2, 50, 200, 36, juce::Justification::centredLeft);

    g.setColour (juce::Colours::white.withAlpha (0.16f));
    g.fillRect ((float) padX, 110.0f, (float) (W - 2 * padX), 1.0f);
    g.fillRect ((float) padX, 398.0f, (float) (W - 2 * padX), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    for (auto x : { secShift.getX() - 16, secSample.getX() - 9 })
        g.fillRect ((float) x - 0.5f, 412.0f, 1.0f, 200.0f);

    g.setFont (Fonts::silkMed (11.5f, 0.06f));
    g.setColour (Pal::silkLo);
    g.drawText ("DAWs don't tell plugins the key: pick it, or send the music bus", secSong.getX(), 592, secSong.getWidth(), 15, juce::Justification::centredLeft);
    g.drawText ("to the side chain and press LEARN SONG KEY.", secSong.getX(), 607, secSong.getWidth(), 15, juce::Justification::centredLeft);
    g.drawText ("Tempo is shown, not changed.", secShift.getX(), 607, secShift.getWidth(), 15, juce::Justification::centredLeft);
    g.drawText ("Plays in the song key + tempo, in time.", secSample.getX(), 622, secSample.getWidth(), 15, juce::Justification::centredLeft);
}

void AutoFindAudioProcessorEditor::updateLocks()
{
    const bool up = proc.upgraded.load();
    shiftKey.setLocked (! afind::gate::liveShiftAllowed (up));
    playKey.setLocked (! afind::gate::samplePlayAllowed (up));
    dragOut.locked = ! afind::gate::exportAllowed (up);
    songLearnKey.getProperties().set ("locked", ! afind::gate::songLearnAllowed (up));
    songLearnKey.setMouseCursor (afind::gate::songLearnAllowed (up) ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);

    const auto& li = proc.licenceInfo;
    const auto t = li.buttonText();
    const bool warnCol = li.kind == hz::LicenceInfo::trialExpired || li.kind == hz::LicenceInfo::needsActivation;
    if (licenceButton.getButtonText() != t || (bool) licenceButton.getProperties()["warn"] != warnCol || licenceButton.getWidth() == 0)
    {
        licenceButton.setButtonText (t);
        licenceButton.getProperties().set ("warn", warnCol);
        const int w = (int) std::ceil (textWidth (Fonts::led (11.5f, 0.1f), t)) + 24;
        licenceButton.setBounds (padX, 88, w, 20);
        licenceButton.repaint();
    }
}

void AutoFindAudioProcessorEditor::timerCallback()
{
    if (const int v = proc.licenceVersion.load(); v != seenLicenceVersion)
    {
        seenLicenceVersion = v;
        proPanel.licenceChanged();
        updateLocks();
        repaint();
    }
    using APP = AutoFindAudioProcessor;
    const bool up = proc.upgraded.load();
    const auto e = proc.resolve();
    const int songRoot = juce::roundToInt (proc.apvts.getRawParameterValue ("songRoot")->load());
    const bool songMinor = proc.apvts.getRawParameterValue ("songMode")->load() > 0.5f;
    const bool songSet = proc.songKeySet();

    finder.track = proc.getFound (APP::trackTarget);
    finder.learning = proc.isLearning (APP::trackTarget);
    finder.heard = proc.heardSignal (APP::trackTarget);
    finder.learnProgress = proc.learnProgress (APP::trackTarget);
    finder.songLearning = proc.isLearning (APP::songTarget);
    finder.eff = e; finder.songSet = songSet; finder.songRoot = songRoot; finder.songMinor = songMinor;
    finder.shiftOn = proc.apvts.getRawParameterValue ("shift")->load() > 0.5f;
    finder.hostBpm = proc.uiHostBpm.load();
    finder.tick (up);

    for (int i = 0; i < 12; ++i)
    {
        auto* b = noteKeys[i];
        const auto name = keymath::noteName (i, songMinor);
        if (b->getButtonText() != name) b->setButtonText (name);
        const bool on = songSet && i == songRoot;
        if (b->getToggleState() != on) b->setToggleState (on, juce::dontSendNotification);
    }
    if (minorKey.getToggleState() != (songSet && songMinor)) minorKey.setToggleState (songSet && songMinor, juce::dontSendNotification);
    if (majorKey.getToggleState() != (songSet && ! songMinor)) majorKey.setToggleState (songSet && ! songMinor, juce::dontSendNotification);
    const bool sl = proc.isLearning (APP::songTarget);
    if ((bool) songLearnKey.getProperties()["lit"] != sl) { songLearnKey.getProperties().set ("lit", sl); songLearnKey.repaint(); }
    const bool ll = finder.learning;
    if ((bool) learnButton.getProperties()["lit"] != ll) { learnButton.getProperties().set ("lit", ll); learnButton.repaint(); }

    shiftKey.showValue (proc.apvts.getRawParameterValue ("shift")->load() > 0.5f && e.liveAllowed);
    relativeKey.showValue (proc.apvts.getRawParameterValue ("relative")->load() > 0.5f);
    voiceKey.showValue (proc.apvts.getRawParameterValue ("voice")->load() > 0.5f);
    playKey.showValue (proc.apvts.getRawParameterValue ("play")->load() > 0.5f && afind::gate::samplePlayAllowed (up));
    const bool hasSample = proc.getSample() != nullptr;
    ejectKey.setEnabled (hasSample);
    playKey.setEnabled (hasSample);

    // ── LED ──
    ledProgress = -1.0f; ledWarn = false;
    ledRightLabel = "SONG TEMPO";
    ledRightText = proc.uiHostBpm.load() > 0 ? bpmText (proc.uiHostBpm.load()) : juce::String ("--");
    const auto s = proc.getSample();
    if (flash.isNotEmpty() && juce::Time::getMillisecondCounter() < flashUntil)
    {
        ledLabel = "AUTOFIND"; ledText = flash; ledWarn = flashIsError;
    }
    else if (finder.learning && ! finder.heard)
    {
        ledLabel = "LEARNING"; ledText = "PRESS PLAY: AUTOFIND LISTENS TO THE TRACK"; ledProgress = 0.0f;
    }
    else if (finder.learning)
    {
        ledLabel = "LEARNING"; ledProgress = finder.learnProgress;
        ledText = "LISTENING" + ellipsis + " " + juce::String (juce::roundToInt (ledProgress * 100.0f)) + "%";
    }
    else if (sl)
    {
        ledLabel = "LEARNING SONG KEY";
        if (! proc.sidechainConnected()) { ledText = "NO SIDE CHAIN: PICK ONE AT THE TOP OF THE PLUGIN"; ledWarn = true; }
        else if (! proc.heardSignal (APP::songTarget)) ledText = "PLAY THE SONG: LISTENING TO THE SIDE CHAIN";
        else { ledProgress = proc.learnProgress (APP::songTarget); ledText = "LISTENING TO THE SONG" + ellipsis + " " + juce::String (juce::roundToInt (ledProgress * 100.0f)) + "%"; }
    }
    else if (s != nullptr && proc.isAnalysingSample())
    {
        ledLabel = "SAMPLE"; ledText = "READING ITS KEY + TEMPO" + ellipsis;
    }
    else if (e.samplePlaying)
    {
        auto l = proc.getLoop();
        ledLabel = "SAMPLE";
        ledText = l != nullptr ? "PLAYS IN " + (l->targetRoot >= 0 ? keymath::keyName (l->targetRoot, l->targetMinor) : juce::String ("ITS OWN KEY")) + " AT " + bpmText (l->playBpm) + " BPM"
                               : "SHIFTING + STRETCHING" + ellipsis;
        if (! proc.uiPlaying.load()) ledText = "PRESS PLAY: IT PLAYS IN TIME";
    }
    else if (! songSet)
    {
        ledLabel = finder.track.valid() ? (finder.track.isHit ? "HIT AT " + keymath::noteName (finder.track.root, true) : "TRACK " + keymath::keyName (finder.track.root, finder.track.minor)) : "SONG KEY";
        ledText = "PICK THE SONG KEY BELOW";
    }
    else if (! finder.track.valid())
    {
        ledLabel = "TRACK"; ledText = "PRESS LEARN, THEN PLAY THE TRACK";
    }
    else if (e.plan.total == 0)
    {
        ledLabel = "IN KEY"; ledText = finder.track.isHit ? "THE HIT IS ON A GOOD NOTE: NO SHIFT" : e.plan.relativeMatch ? "RELATIVE KEY: SAME NOTES, NO SHIFT" : "ALREADY IN THE SONG KEY";
    }
    else if (! e.liveAllowed)
    {
        ledLabel = "SHIFT NEEDED"; ledText = keymath::semisText (e.plan.total) + dot + "UPGRADE TO SHIFT LIVE"; ledWarn = true;
    }
    else if (! finder.shiftOn)
    {
        ledLabel = "LIVE SHIFT OFF"; ledText = "SHIFT NEEDED: " + keymath::semisText (e.plan.total);
    }
    else
    {
        ledLabel = "SHIFTING";
        ledText = finder.track.isHit ? "HIT " + keymath::noteName (finder.track.root, true) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + keymath::noteInKey (e.plan.targetRoot, songRoot, songMinor) + " (" + keymath::semisText (e.plan.total) + ")"
                                     : keymath::semisText (e.plan.total) + " INTO " + keymath::keyName (e.plan.targetRoot, e.plan.targetMinor);
    }
    sampleView.repaint();
    dragOut.repaint();
    repaint (ledArea.expanded (12));
    repaint (secShift);
}

void AutoFindAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.drawImage (background, getLocalBounds().toFloat());
    const bool up = proc.upgraded.load();
    {
        auto r = ledArea.toFloat();
        drawScreen (g, r);
        auto in = r.reduced (20.0f, 11.0f);
        auto right = in.removeFromRight (92.0f);
        const auto col = ledWarn ? Pal::warn : Pal::accent;
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, ledLabel, in.removeFromTop (16.0f), juce::Justification::centredLeft, Pal::accent.withAlpha (0.75f));
        float fs = 21.0f;
        while (fs > 11.0f && textWidth (Fonts::led (fs, 0.04f), ledText) > in.getWidth() - 6.0f) fs -= 1.0f;
        g.setFont (Fonts::led (fs, 0.04f));
        glowText (g, ledText, in.withTrimmedBottom (ledProgress >= 0.0f ? 6.0f : 0.0f), juce::Justification::centredLeft, col);
        if (ledProgress >= 0.0f)
        {
            auto bar = juce::Rectangle<float> (in.getX(), in.getBottom() - 3.0f, in.getWidth() - 10.0f, 3.0f);
            g.setColour (Pal::accent.withAlpha (0.12f)); g.fillRect (bar);
            g.setColour (Pal::accent); g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, ledProgress)));
        }
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, ledRightLabel, right.removeFromTop (16.0f), juce::Justification::centredRight, Pal::accent.withAlpha (0.75f));
        g.setFont (Fonts::led (21.0f, 0.04f));
        glowText (g, ledRightText, right, juce::Justification::centredRight, Pal::accent);
    }

    auto title = [&] (juce::Rectangle<int> s, const juce::String& t, bool on, bool lockedSection)
    {
        auto r = s.toFloat().withHeight (20.0f).translated (0.0f, 8.0f);
        if (on) { g.setColour (Pal::accent.withAlpha (0.3f)); g.fillEllipse (r.getX() - 2.5f, r.getCentreY() - 6.0f, 12.0f, 12.0f); }
        g.setColour (on ? Pal::accent : Pal::lampOff);
        g.fillEllipse (r.getX() + 1.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);
        const auto f = Fonts::silkBold (16.0f, 0.22f);
        g.setFont (f);
        g.setColour (Pal::silk);
        g.drawText (t, r.withTrimmedLeft (17.0f), juce::Justification::centredLeft);
        if (lockedSection)
            padlock (g, { r.getX() + 17.0f + textWidth (f, t) + 8.0f, r.getY() + 3.0f, 10.0f, 13.0f }, Pal::silkLo);
    };
    title (secSong, "SONG KEY", proc.songKeySet(), false);
    title (secShift, "SHIFT", proc.resolve().shifting, ! afind::gate::liveShiftAllowed (up));
    title (secSample, "SAMPLE", proc.getSample() != nullptr, ! afind::gate::samplePlayAllowed (up));

    // Nudge label + value
    {
        const auto sb = nudge.getBounds();
        auto cell = juce::Rectangle<float> ((float) sb.getCentreX() - 40.0f, (float) sb.getBottom() + 6.0f, 80.0f, 14.0f);
        g.setFont (Fonts::silkSemi (12.5f, 0.16f));
        g.setColour (Pal::silk);
        g.drawText ("NUDGE", cell, juce::Justification::centred);
        g.setFont (Fonts::led (12.5f, 0.04f));
        g.setColour (Pal::accent);
        g.drawText (keymath::semisText (juce::roundToInt (proc.apvts.getRawParameterValue ("nudge")->load())), cell.translated (0, 15.0f), juce::Justification::centred);
    }
    if (! up)
    {
        g.setFont (Fonts::silkMed (12.0f, 0.06f));
        g.setColour (Pal::silkLo);
        g.drawText ("Free finds the key + tempo and shows the shift. Click a padlock to see the upgrade.",
                    juce::Rectangle<int> (padX, H - 22, 700, 14), juce::Justification::centredLeft);
    }
}
