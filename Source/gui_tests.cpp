/*
  gui_tests — headless GUI contract for the fresh SpectralStretch editor
  (task 18, extended by task 19).

  No ComponentPeer, no X display: the editor is created directly from the
  processor, sized, laid out and painted into Images. Hard gates:
    1. editor contract (non-null, resizable, 1280x720 default, 960x540 min)
    2. every APVTS parameter has exactly one bound control
    3. control types (Phase Decorrelation / Residual / Release rotary;
       Bank / FFT / Interpolation ComboBox)
    4. combo selection sync for every choice value (incl. bank 512 and
       FFT 32768) — the reported highlight bug
    5. tooltips (every interactive control has a one-line ASCII tooltip)
    6. importance hierarchy (Speed hero; large/medium/small tiers ordered;
       small dials carry the white accent; normals are magenta)
    7. unit-bearing values (st / s / % / dB / dB/oct / Off; integer values)
    8. pluck choice names Plucked / Bloom
    9. geometry (spectrograph 10-20 % width, >=90 % height, right; knobs
       >=56 px and ~square; no zero-size / out-of-bounds visible child)
   10. no zoom control/component in the waveform area
   11. ASCII-only visible Label/Button/Combo text
   12. snapshots at 960x540 / 1280x720 / 1600x900 (non-blank; advisory PNGs)

  Exit code 0 = all hard gates pass. The PNGs are written to
  build/gui-snapshots/ for the user, never compared pixel-by-pixel.
*/

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "UiLookAndFeel.h"

#include <cstdio>
#include <vector>

#ifndef GUI_SNAPSHOT_DIR
#define GUI_SNAPSHOT_DIR "gui-snapshots"
#endif

namespace
{
    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::printf ("%s %s\n", ok ? "ok   : " : "FAIL : ", what.toRawUTF8());
        if (! ok)
            ++failures;
    }

    void collect (juce::Component& c, std::vector<juce::Component*>& out)
    {
        out.push_back (&c);
        for (int i = 0; i < c.getNumChildComponents(); ++i)
            if (auto* child = c.getChildComponent (i))
                collect (*child, out);
    }

    juce::Component* findById (const std::vector<juce::Component*>& all, const juce::String& id)
    {
        for (auto* c : all)
            if (c->getComponentID() == id)
                return c;
        return nullptr;
    }

    bool isRotary (juce::Slider& s)
    {
        const auto style = s.getSliderStyle();
        return style == juce::Slider::RotaryVerticalDrag
            || style == juce::Slider::RotaryHorizontalDrag
            || style == juce::Slider::RotaryHorizontalVerticalDrag;
    }

    bool isAscii (const juce::String& text)
    {
        const auto* bytes = (const unsigned char*) text.toRawUTF8();
        const auto n = (size_t) text.getNumBytesAsUTF8();
        for (size_t i = 0; i < n; ++i)
            if (bytes[i] > 127)
                return false;
        return true;
    }

    bool containsZoom (const juce::String& s)
    {
        return s.containsIgnoreCase ("zoom");
    }

    juce::Image renderToImage (juce::Component& c, int w, int h)
    {
        c.setSize (w, h);
        juce::Image img (juce::Image::ARGB, w, h, true);
        const juce::Colour sentinel (0xffff00ff);
        juce::Graphics g (img);
        g.fillAll (sentinel);
        c.paintEntireComponent (g, true);
        return img;
    }

    int nonBackgroundPixels (const juce::Image& img)
    {
        const juce::Colour sentinel (0xffff00ff);
        const juce::Colour bg (0xff1b1b1e);
        int count = 0;
        for (int y = 0; y < img.getHeight(); y += 3)
            for (int x = 0; x < img.getWidth(); x += 3)
            {
                const auto p = img.getPixelAt (x, y);
                if (p != sentinel && p != bg)
                    ++count;
            }
        return count;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    SpectralStretchAudioProcessor proc;

    //======================================================================
    // 1. Editor contract.
    auto editor = std::unique_ptr<juce::AudioProcessorEditor> (proc.createEditor());
    check (editor != nullptr, "editor: createEditor() returns non-null");
    if (editor == nullptr)
    {
        std::printf ("gui_tests: FAIL\n");
        return 1;
    }

    check (proc.hasEditor(), "editor: hasEditor() == true");
    check (editor->isResizable(), "editor: resizable");
    check (editor->getWidth() == 1280 && editor->getHeight() == 720,
           juce::String ("editor: default size 1280x720 (actual ")
               + juce::String (editor->getWidth()) + "x" + juce::String (editor->getHeight()) + ")");
    check (editor->getWidth() > editor->getHeight(), "editor: horizontal (width > height)");
    check (editor->getConstrainer() != nullptr, "editor: has a size constrainer");
    if (auto* constrainer = editor->getConstrainer())
    {
        check (constrainer->getMinimumWidth() == 960 && constrainer->getMinimumHeight() == 540,
               "editor: minimum size 960x540");
    }

    editor->setSize (1280, 720);

    std::vector<juce::Component*> all;
    collect (*editor, all);

    //======================================================================
    // 2. Every APVTS parameter has exactly one bound control.
    int boundParams = 0;
    int paramCount = 0;
    for (auto* p : proc.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr)
            continue;
        ++paramCount;

        const auto id = ranged->getParameterID();
        int matches = 0;
        juce::Component* found = nullptr;
        for (auto* c : all)
            if (c->getComponentID() == id
                && (dynamic_cast<juce::Slider*> (c) != nullptr
                    || dynamic_cast<juce::ComboBox*> (c) != nullptr
                    || dynamic_cast<juce::ToggleButton*> (c) != nullptr))
            {
                ++matches;
                found = c;
            }

        if (matches != 1)
            check (false, "parameter '" + id + "' bound exactly once (found "
                              + juce::String (matches) + ")");
        else
            ++boundParams;

        juce::ignoreUnused (found);
    }
    check (boundParams == paramCount && paramCount > 0,
           "parameters: " + juce::String (boundParams) + "/" + juce::String (paramCount)
               + " APVTS parameters have exactly one bound control");

    auto findControl = [&] (const juce::String& id) -> juce::Component*
    {
        return findById (all, id);
    };

    //======================================================================
    // 3. Required control types.
    for (const char* id : { "phaseDecorrelation", "residual", "release" })
    {
        auto* c = findControl (id);
        auto* s = dynamic_cast<juce::Slider*> (c);
        check (s != nullptr && isRotary (*s),
               juce::String ("control type: '") + id + "' is a rotary Slider");
    }
    for (const char* id : { "bankSize", "fftSize", "interpolationMode" })
    {
        auto* c = findControl (id);
        check (dynamic_cast<juce::ComboBox*> (c) != nullptr,
               juce::String ("control type: '") + id + "' is a ComboBox");
    }

    //======================================================================
    // 4. Combo selection sync for EVERY choice value. This is the reported
    //    bug: the combo must show the parameter's true index (selectedId is
    //    1-based), including bank 512 (index 8) and FFT 32768 (index 6).
    auto pump = []
    {
#if JUCE_MODAL_LOOPS_PERMITTED
        juce::MessageManager::getInstance()->runDispatchLoopUntil (4);
#endif
    };

    for (const char* id : { "bankSize", "fftSize", "interpolationMode" })
    {
        auto* combo = dynamic_cast<juce::ComboBox*> (findControl (id));
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
            proc.apvts.getParameter (id));
        check (combo != nullptr && choice != nullptr,
               juce::String ("combo sync: '") + id + "' is a choice parameter with a ComboBox");
        if (combo == nullptr || choice == nullptr)
            continue;

        check (combo->getNumItems() == choice->choices.size(),
               juce::String ("combo sync: '") + id + "' item count matches the parameter");

        bool allOk = true;
        for (int i = 0; i < choice->choices.size(); ++i)
        {
            const float norm = choice->choices.size() > 1
                             ? (float) i / (float) (choice->choices.size() - 1)
                             : 0.0f;
            choice->setValueNotifyingHost (norm);
            pump();

            const bool ok = combo->getSelectedId() == i + 1
                         && combo->getSelectedItemIndex() == i;
            if (! ok)
            {
                check (false, "combo sync: '" + juce::String (id) + "' index "
                                  + juce::String (i) + " ('" + choice->choices[i]
                                  + "') -> selectedId " + juce::String (combo->getSelectedId()));
                allOk = false;
            }
        }
        check (allOk, juce::String ("combo sync: '") + id + "' selects the true index for all "
                          + juce::String (choice->choices.size()) + " values");
    }

    // Explicitly pin the two values called out by the brief.
    if (auto* combo = dynamic_cast<juce::ComboBox*> (findControl ("bankSize")))
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
                proc.apvts.getParameter ("bankSize")))
        {
            for (int i = 0; i < choice->choices.size(); ++i)
                if (choice->choices[i] == "512")
                {
                    choice->setValueNotifyingHost ((float) i / (float) (choice->choices.size() - 1));
                    pump();
                    check (combo->getSelectedId() == i + 1,
                           "combo sync: bank 512 (index " + juce::String (i)
                               + ") -> selectedId " + juce::String (combo->getSelectedId()));
                }
        }
    }
    if (auto* combo = dynamic_cast<juce::ComboBox*> (findControl ("fftSize")))
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
                proc.apvts.getParameter ("fftSize")))
        {
            for (int i = 0; i < choice->choices.size(); ++i)
                if (choice->choices[i] == "32768")
                {
                    choice->setValueNotifyingHost ((float) i / (float) (choice->choices.size() - 1));
                    pump();
                    check (combo->getSelectedId() == i + 1,
                           "combo sync: FFT 32768 (index " + juce::String (i)
                               + ") -> selectedId " + juce::String (combo->getSelectedId()));
                }
        }
    }

    //======================================================================
    // 4b. Unit-bearing value text (task 19). These read the parameters'
    //     own getCurrentValueAsText(), i.e. the same string the UI shows.
    auto setValue = [&] (const char* id, float value)
    {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id)))
            rp->setValueNotifyingHost (rp->getNormalisableRange().convertTo0to1 (value));
    };
    auto textOf = [&] (const char* id)
    {
        auto* p = proc.apvts.getParameter (id);
        return p != nullptr ? p->getCurrentValueAsText() : juce::String ("<missing>");
    };
    auto checkText = [&] (const char* id, const juce::String& expected)
    {
        const auto actual = textOf (id);
        check (actual == expected,
               juce::String ("units: '") + id + "' shows '" + expected
                   + "' (actual '" + actual + "')");
    };

    checkText ("speed", "100 %");
    checkText ("pitch", "0.0 st");
    setValue ("formantSemis", 12.0f);
    checkText ("formantSemis", "+12.0 st");
    setValue ("formantSemis", 0.0f);
    setValue ("cloneShift", -5.0f);
    checkText ("cloneShift", "-5.0 st");
    setValue ("cloneShift", 12.0f);

    checkText ("cutoff", "Off");
    setValue ("cutoff", 0.01f);                 // -40 dB linear amplitude
    checkText ("cutoff", "-40.0 dB");
    setValue ("cutoff", 0.0f);

    checkText ("sineLimiterThreshold", "Off");
    setValue ("sineLimiterThreshold", -40.0f);
    checkText ("sineLimiterThreshold", "-40.0 dB");
    setValue ("sineLimiterThreshold", 0.0f);

    checkText ("release", "0.00 s");
    setValue ("release", 0.5f);                // 0.5 * 1.5 s
    checkText ("release", "0.75 s");
    setValue ("release", 0.0f);

    checkText ("spectralTilt", "0.0 dB/oct");
    setValue ("spectralTilt", 1.0f);           // 6.02 * 1
    checkText ("spectralTilt", "6.0 dB/oct");
    setValue ("spectralTilt", 0.0f);

    checkText ("mix", "100 %");
    checkText ("balance", "50 %");
    checkText ("cloneAmount", "0 %");
    checkText ("gain", "0.0 dB");
    checkText ("combRate", "0.00 Hz");
    checkText ("seed", "42");
    checkText ("combNotches", "2");
    checkText ("blurWidth", "2");
    checkText ("blurTension", "0 %");
    setValue ("blurTension", 0.5f);
    checkText ("blurTension", "+50 %");
    setValue ("blurTension", 0.0f);

    check (textOf ("pluckCurve") == "Plucked",
           "pluck curve: default choice text is 'Plucked'");

    //======================================================================
    // 4c. Every interactive control carries a one-line ASCII tooltip.
    int tooltipCount = 0;
    bool tooltipsOk = true;
    for (auto* c : all)
    {
        if (! c->isVisible())
            continue;
        if (dynamic_cast<juce::Slider*> (c) == nullptr
            && dynamic_cast<juce::ComboBox*> (c) == nullptr
            && dynamic_cast<juce::ToggleButton*> (c) == nullptr)
            continue;

        ++tooltipCount;
        auto* tip = dynamic_cast<juce::SettableTooltipClient*> (c);
        const auto text = tip != nullptr ? tip->getTooltip() : juce::String();
        if (text.isEmpty() || ! isAscii (text) || text.containsChar ('\n'))
        {
            check (false, "tooltip: control '" + c->getComponentID()
                              + "' has a missing/non-ASCII/multi-line tooltip");
            tooltipsOk = false;
        }
    }
    check (tooltipsOk && tooltipCount > 0,
           "tooltips: all " + juce::String (tooltipCount)
               + " interactive controls have a one-line ASCII tooltip");

    //======================================================================
    // 4d. Importance hierarchy (task 19). At the 1280x720 default the tier
    //     diameters are exact; smaller windows scale but stay ordered.
    auto knobOf = [&] (const char* id) -> juce::Slider*
    {
        return dynamic_cast<juce::Slider*> (findControl (id));
    };
    auto knobSize = [&] (const char* id)
    {
        auto* s = knobOf (id);
        return s != nullptr ? juce::jmin (s->getWidth(), s->getHeight()) : 0;
    };

    struct TierSpec { const char* id; int lo; int hi; };
    const TierSpec largeTier[] = {
        { "pitch", 88, 96 }, { "formantSemis", 88, 96 }, { "refractor", 88, 96 },
        { "cutoff", 88, 96 }, { "residual", 88, 96 }, { "release", 88, 96 } };
    const TierSpec mediumTier[] = {
        { "phaseDecorrelation", 72, 80 }, { "blurAmount", 72, 80 },
        { "spectralTilt", 72, 80 }, { "balance", 72, 80 },
        { "sineLimiterThreshold", 72, 80 }, { "mix", 72, 80 },
        { "gain", 72, 80 }, { "cloneAmount", 72, 80 } };
    const TierSpec smallTier[] = {
        { "cloneShift", 56, 64 }, { "cloneSpread", 56, 64 },
        { "combSweep", 56, 64 }, { "combNotches", 56, 64 },
        { "combRate", 56, 64 }, { "blurWidth", 56, 64 },
        { "blurTension", 56, 64 }, { "pluckAmount", 56, 64 },
        { "seed", 56, 64 } };

    const int speedSize = knobSize ("speed");
    check (speedSize >= 112 && speedSize <= 120,
           "hierarchy: Speed is the hero (" + juce::String (speedSize) + " px, 112-120)");
    bool largest = speedSize > 0;
    for (auto* c : all)
        if (auto* s = dynamic_cast<juce::Slider*> (c))
            if (s->getComponentID() != "speed")
                largest = largest && speedSize > juce::jmin (s->getWidth(), s->getHeight());
    check (largest, "hierarchy: Speed is the largest knob");

    auto checkTier = [&] (const TierSpec& spec, const char* name)
    {
        const int size = knobSize (spec.id);
        check (size >= spec.lo && size <= spec.hi,
               juce::String ("hierarchy: '") + spec.id + "' is " + name + " ("
                   + juce::String (size) + " px, " + juce::String (spec.lo) + "-"
                   + juce::String (spec.hi) + ")");
        return size;
    };
    int largestLarge = 0, smallestLarge = 100000;
    for (const auto& spec : largeTier)
    {
        const int s = checkTier (spec, "large");
        largestLarge = juce::jmax (largestLarge, s);
        smallestLarge = juce::jmin (smallestLarge, s);
    }
    int largestMedium = 0, smallestMedium = 100000;
    for (const auto& spec : mediumTier)
    {
        const int s = checkTier (spec, "medium");
        largestMedium = juce::jmax (largestMedium, s);
        smallestMedium = juce::jmin (smallestMedium, s);
    }
    int largestSmall = 0, smallestSmall = 100000;
    for (const auto& spec : smallTier)
    {
        const int s = checkTier (spec, "small");
        largestSmall = juce::jmax (largestSmall, s);
        smallestSmall = juce::jmin (smallestSmall, s);
    }
    check (speedSize > largestLarge && smallestLarge > largestMedium
               && smallestMedium > largestSmall,
           "hierarchy: tier sizes are strictly ordered hero > large > medium > small");

    // Accent markers are display properties/colours, not pixel checks.
    bool accentsOk = true;
    for (const auto& spec : smallTier)
    {
        auto* s = knobOf (spec.id);
        if (s == nullptr
            || s->getProperties().getWithDefault ("accent", "") != "white"
            || s->findColour (juce::Slider::rotarySliderFillColourId) != UiTheme::accentWhite)
        {
            check (false, juce::String ("accent: small knob '") + spec.id + "' is not white");
            accentsOk = false;
        }
    }
    auto normalMagenta = [&] (const char* id)
    {
        auto* s = knobOf (id);
        return s != nullptr
            && s->getProperties().getWithDefault ("accent", "") == "magenta"
            && s->findColour (juce::Slider::rotarySliderFillColourId) == UiTheme::accent;
    };
    for (const char* id : { "speed", "pitch", "cutoff", "phaseDecorrelation", "mix" })
        if (! normalMagenta (id))
        {
            check (false, juce::String ("accent: normal knob '") + id + "' is not magenta");
            accentsOk = false;
        }
    check (accentsOk, "accent: small dials white, normal dials magenta (no green)");
    check (UiTheme::accent != juce::Colour (0xff7bd34f),
           "accent: the old green is gone");
    check (knobOf ("speed") != nullptr
               && (bool) knobOf ("speed")->getProperties().getWithDefault ("heroRing", false),
           "hierarchy: Speed carries the highlighted hero ring");

    //======================================================================
    // 4e. Pluck choice names (IDs/indices/engine unchanged).
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
            proc.apvts.getParameter ("pluckCurve")))
    {
        check (choice->choices == juce::StringArray { "Plucked", "Bloom" },
               "pluck: choices are 'Plucked' / 'Bloom'");
    }
    else
    {
        check (false, "pluck: 'pluckCurve' is a choice parameter");
    }
    if (auto* combo = dynamic_cast<juce::ComboBox*> (findControl ("pluckCurve")))
    {
        check (combo->getNumItems() == 2
                   && combo->getItemText (0) == "Plucked"
                   && combo->getItemText (1) == "Bloom",
               "pluck: ComboBox items are 'Plucked' / 'Bloom'");
    }
    else
    {
        check (false, "pluck: 'pluckCurve' is a ComboBox");
    }

    // Restore defaults after the value/choice probes (snapshots show defaults).
    for (auto* p : proc.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            ranged->setValueNotifyingHost (ranged->getDefaultValue());
    pump();

    //======================================================================
    // 5. Geometry.
    auto* spectro = findControl ("spectrograph");
    auto* waveform = findControl ("waveform");
    check (spectro != nullptr && spectro->isVisible(), "geometry: spectrograph exists and is visible");
    check (waveform != nullptr && waveform->isVisible(), "geometry: waveform exists and is visible");

    if (spectro != nullptr)
    {
        const auto b = spectro->getBounds();
        const float widthPct = 100.0f * (float) b.getWidth() / (float) editor->getWidth();
        const float heightPct = 100.0f * (float) b.getHeight() / (float) editor->getHeight();
        check (widthPct >= 10.0f && widthPct <= 20.0f,
               "geometry: spectrograph width " + juce::String (widthPct, 2) + " % of editor (10-20)");
        check (heightPct >= 90.0f,
               "geometry: spectrograph height " + juce::String (heightPct, 2) + " % of editor (>=90)");
        check (b.getX() > editor->getWidth() / 2,
               "geometry: spectrograph is on the right");
    }

    int knobCount = 0;
    int minKnob = 100000;
    bool knobsOk = true;
    for (auto* c : all)
    {
        auto* s = dynamic_cast<juce::Slider*> (c);
        if (s == nullptr)
            continue;
        ++knobCount;
        const int w = s->getWidth();
        const int h = s->getHeight();
        minKnob = juce::jmin (minKnob, juce::jmin (w, h));
        const float ratio = (float) juce::jmin (w, h) / (float) juce::jmax (1, juce::jmax (w, h));
        const bool square = ratio >= 0.85f;
        if (! (w >= 56 && h >= 56 && square))
        {
            check (false, "geometry: knob '" + s->getComponentID() + "' is "
                              + juce::String (w) + "x" + juce::String (h));
            knobsOk = false;
        }
    }
    check (knobsOk && knobCount > 0,
           "geometry: " + juce::String (knobCount) + " rotary knobs are >=56 px and ~square (min "
               + juce::String (minKnob) + " px)");

    bool boundsOk = true;
    for (auto* c : all)
    {
        if (c == editor.get() || ! c->isVisible())
            continue;
        auto* parent = c->getParentComponent();
        if (c->getWidth() <= 0 || c->getHeight() <= 0)
        {
            check (false, "geometry: zero-size visible child '" + c->getComponentID() + "'");
            boundsOk = false;
        }
        else if (parent != nullptr && ! parent->getLocalBounds().contains (c->getBounds()))
        {
            check (false, "geometry: out-of-bounds visible child '" + c->getComponentID() + "'");
            boundsOk = false;
        }
    }
    check (boundsOk, "geometry: no zero-size or out-of-bounds visible child");

    // Same geometry contract at the minimum and a large size.
    bool otherSizesOk = true;
    for (const auto size : { std::pair<int, int> { 960, 540 }, std::pair<int, int> { 1600, 900 } })
    {
        editor->setSize (size.first, size.second);
        for (auto* c : all)
        {
            if (c == editor.get() || ! c->isVisible())
                continue;
            auto* parent = c->getParentComponent();
            if (c->getWidth() <= 0 || c->getHeight() <= 0
                || (parent != nullptr && ! parent->getLocalBounds().contains (c->getBounds())))
            {
                otherSizesOk = false;
                check (false, "geometry: out-of-bounds at "
                                  + juce::String (size.first) + "x" + juce::String (size.second)
                                  + " ('" + c->getComponentID() + "')");
            }
        }
        for (auto* c : all)
        {
            auto* s = dynamic_cast<juce::Slider*> (c);
            if (s == nullptr)
                continue;
            const int w = s->getWidth();
            const int h = s->getHeight();
            if (w < 56 || h < 56 || (float) juce::jmin (w, h) / (float) juce::jmax (1, juce::jmax (w, h)) < 0.85f)
            {
                otherSizesOk = false;
                check (false, "geometry: knob '" + s->getComponentID() + "' is "
                                  + juce::String (w) + "x" + juce::String (h) + " at "
                                  + juce::String (size.first) + "x" + juce::String (size.second));
            }
        }
    }
    check (otherSizesOk, "geometry: 960x540 and 1600x900 also in-bounds with >=56 px square knobs");
    editor->setSize (1280, 720);

    //======================================================================
    // 6. No zoom control/component in the waveform area (or anywhere).
    bool zoomFound = false;
    for (auto* c : all)
        if (containsZoom (c->getName()) || containsZoom (c->getComponentID()))
        {
            check (false, "no zoom: unexpected component '" + c->getName() + "'");
            zoomFound = true;
        }
    if (waveform != nullptr)
    {
        std::vector<juce::Component*> waveTree;
        collect (*waveform, waveTree);
        for (auto* c : waveTree)
        {
            if (containsZoom (c->getName()) || containsZoom (c->getComponentID()))
                zoomFound = true;
            if (auto* label = dynamic_cast<juce::Label*> (c))
                if (containsZoom (label->getText()))
                    zoomFound = true;
            if (auto* button = dynamic_cast<juce::Button*> (c))
                if (containsZoom (button->getButtonText()))
                    zoomFound = true;
        }
    }
    check (waveform != nullptr && ! containsZoom ("waveform"),
           "no zoom: waveform has no zoom controls or state");
    check (! zoomFound, "no zoom: no component named/identified 'zoom'");

    //======================================================================
    // 7. ASCII-only visible text (labels, buttons, combo items).
    int textCount = 0;
    bool asciiOk = true;
    for (auto* c : all)
    {
        if (! c->isVisible())
            continue;
        juce::StringArray texts;
        if (auto* label = dynamic_cast<juce::Label*> (c))
            texts.add (label->getText());
        if (auto* button = dynamic_cast<juce::Button*> (c))
            texts.add (button->getButtonText());
        if (auto* combo = dynamic_cast<juce::ComboBox*> (c))
        {
            texts.add (combo->getText());
            for (int i = 0; i < combo->getNumItems(); ++i)
                texts.add (combo->getItemText (i));
        }
        for (const auto& t : texts)
        {
            if (t.isEmpty())
                continue;
            ++textCount;
            if (! isAscii (t))
            {
                check (false, "ASCII: non-ASCII visible text '" + t + "'");
                asciiOk = false;
            }
        }
    }
    check (asciiOk, "ASCII: all " + juce::String (textCount) + " visible texts are ASCII-only");

    //======================================================================
    // 8. Render at the three sizes and write advisory PNG snapshots.
    //    Restore the parameter defaults first so the snapshots show the
    //    default UI (the combo-sync test above left 512 / 32768 selected).
    for (auto* p : proc.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            ranged->setValueNotifyingHost (ranged->getDefaultValue());
    pump();

    const struct { int w, h; } sizes[] = { { 960, 540 }, { 1280, 720 }, { 1600, 900 } };
    juce::File dir (GUI_SNAPSHOT_DIR);
    dir.createDirectory();

    for (const auto& size : sizes)
    {
        const auto img = renderToImage (*editor, size.w, size.h);
        const int painted = nonBackgroundPixels (img);
        check (painted > 100,
               "render: " + juce::String (size.w) + "x" + juce::String (size.h)
                   + " paints non-blank (" + juce::String (painted) + " sampled pixels)");

        const auto file = dir.getChildFile ("editor_" + juce::String (size.w) + "x"
                                            + juce::String (size.h) + ".png");
        // Write a fresh file: createOutputStream() can leave the old tail in
        // place, which would concatenate repeated snapshots across runs.
        file.deleteFile();
        auto stream = file.createOutputStream();
        juce::PNGImageFormat png;
        const bool written = stream != nullptr && png.writeImageToStream (img, *stream);
        check (written, "snapshot: wrote " + file.getFullPathName());
        if (written)
            std::printf ("info : snapshot %s\n", file.getFullPathName().toRawUTF8());
    }

    std::printf (failures == 0 ? "gui_tests: PASS\n" : "gui_tests: FAIL\n");
    return failures == 0 ? 0 : 1;
}
