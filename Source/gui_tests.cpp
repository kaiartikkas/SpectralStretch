/*
  gui_tests — headless GUI contract for the fresh SpectralStretch editor
  (task 18, extended by tasks 19 and 20).

  No ComponentPeer, no X display: the editor is created directly from the
  processor, sized, laid out and painted into Images. Hard gates:
    1. editor contract (non-null, resizable, 1120x640 default, 800x450 min)
    2. every APVTS parameter has exactly one bound control
    3. control types (Phase Decorrelation / Residual / Release rotary;
       Bank / FFT / Interpolation / Pluck Curve ComboBox)
    4. combo selection sync for every choice value (incl. bank 512 and
       FFT 32768) — the reported highlight bug
    5. tooltips (every interactive control has a one-line ASCII tooltip)
    6. importance hierarchy (heroes Speed/Refractor/Cutoff/Blur, the four
       largest; FIXED pixel zone 96/72/60/48 at every size, small = hero/2;
       the deltas stay obvious; small dials white, medium/large magenta)
    7. unit-bearing values (st / s / % / dB / dB/oct / Off; integer values)
    8. pluck choice names 'Plucked 1/h' / 'Bloom linear'
    9. arcs: `arcFrom` table, inverted Sine Limiter, Seed `noArc`; hero
       style white disc / black marker / magenta arc / no ring
    9b. groups (task 21): nine visible cards with exact headers
       (MOTION/TONAL/TEXTURE/CLONE/COMB/BLUR/SPECTRAL/ENGINE/OUTPUT), every
       control in exactly one group, the four heroes in their groups, and
       no card/control overlap or clipping at all three sizes
   10. geometry (spectrograph 14-18 % width, >=90 % height, right; waveform
       >=20 % height; knobs square, >=48 px at every size; no overlap /
       zero-size / out-of-bounds visible child)
   11. no zoom control/component in the waveform area
   12. ASCII-only visible Label/Button/Combo text
   13. snapshots at 800x450 / 1120x640 / 1600x900 (non-blank; advisory PNGs)

  Exit code 0 = all hard gates pass. The PNGs are written to
  build/gui-snapshots/ for the user, never compared pixel-by-pixel.
*/

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "UiLookAndFeel.h"
#include "UiSpectrograph.h"
#include "UiWaveform.h"

#include <algorithm>
#include <cmath>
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

    juce::Image paintToImage (juce::Component& c)
    {
        juce::Image img (juce::Image::ARGB,
                         juce::jmax (1, c.getWidth()),
                         juce::jmax (1, c.getHeight()), true);
        const juce::Colour sentinel (0xffff00ff);
        juce::Graphics g (img);
        g.fillAll (sentinel);
        c.paintEntireComponent (g, true);
        return img;
    }

    int maxChannelDifference (juce::Colour a, juce::Colour b)
    {
        return juce::jmax (std::abs ((int) a.getRed()   - (int) b.getRed()),
                           std::abs ((int) a.getGreen() - (int) b.getGreen()),
                           std::abs ((int) a.getBlue()  - (int) b.getBlue()));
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
    check (editor->getWidth() == 1120 && editor->getHeight() == 640,
           juce::String ("editor: default size 1120x640 (actual ")
               + juce::String (editor->getWidth()) + "x" + juce::String (editor->getHeight()) + ")");
    check (editor->getWidth() > editor->getHeight(), "editor: horizontal (width > height)");
    check (editor->getConstrainer() != nullptr, "editor: has a size constrainer");
    if (auto* constrainer = editor->getConstrainer())
    {
        check (constrainer->getMinimumWidth() == 800 && constrainer->getMinimumHeight() == 450,
               "editor: minimum size 800x450");
    }

    editor->setSize (1120, 640);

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
        for (auto* c : all)
            if (c->getComponentID() == id
                && (dynamic_cast<juce::Slider*> (c) != nullptr
                    || dynamic_cast<juce::ComboBox*> (c) != nullptr
                    || dynamic_cast<juce::ToggleButton*> (c) != nullptr))
                ++matches;

        if (matches != 1)
            check (false, "parameter '" + id + "' bound exactly once (found "
                              + juce::String (matches) + ")");
        else
            ++boundParams;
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
    for (const char* id : { "bankSize", "fftSize", "interpolationMode", "pluckCurve" })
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

    auto restoreDefaults = [&] ()
    {
        for (auto* p : proc.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                ranged->setValueNotifyingHost (ranged->getDefaultValue());
        pump();
    };

    for (const char* id : { "bankSize", "fftSize", "interpolationMode", "pluckCurve" })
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
    restoreDefaults();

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

    check (textOf ("pluckCurve") == "Plucked 1/h",
           "pluck curve: default choice text is 'Plucked 1/h'");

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
    // 4d. Importance hierarchy (task 20, fixed-zone refinement task 21).
    //     Four heroes; the tier diameters are 96/72/60/48 px at EVERY size
    //     (small = hero / 2 exactly), so resizing never grows the dials.
    auto knobOf = [&] (const char* id) -> juce::Slider*
    {
        return dynamic_cast<juce::Slider*> (findControl (id));
    };
    auto knobSize = [&] (const char* id)
    {
        auto* s = knobOf (id);
        return s != nullptr ? juce::jmin (s->getWidth(), s->getHeight()) : 0;
    };

    const char* heroIDs[]   = { "speed", "refractor", "cutoff", "blurAmount" };
    const char* largeIDs[]  = { "pitch", "formantSemis", "residual", "release" };
    const char* mediumIDs[] = { "phaseDecorrelation", "spectralTilt", "balance",
                                "sineLimiterThreshold", "mix", "gain", "cloneAmount" };
    const char* smallIDs[]  = { "cloneShift", "cloneSpread", "combSweep", "combNotches",
                                "combRate", "blurWidth", "blurTension", "pluckAmount",
                                "seed" };

    auto checkTiers = [&] (const juce::String& where, int hero, int large, int medium, int small)
    {
        bool ok = true;
        const auto expect = [&] (const char* const* ids, int n, int want, const char* tier)
        {
            for (int i = 0; i < n; ++i)
            {
                const int s = knobSize (ids[i]);
                if (s != want)
                {
                    check (false, "hierarchy at " + where + ": '" + juce::String (ids[i])
                                      + "' is " + juce::String (s) + " px, expected "
                                      + juce::String (want) + " (" + tier + ")");
                    ok = false;
                }
            }
        };
        expect (heroIDs, (int) (sizeof (heroIDs) / sizeof (heroIDs[0])), hero, "hero");
        expect (largeIDs, (int) (sizeof (largeIDs) / sizeof (largeIDs[0])), large, "large");
        expect (mediumIDs, (int) (sizeof (mediumIDs) / sizeof (mediumIDs[0])), medium, "medium");
        expect (smallIDs, (int) (sizeof (smallIDs) / sizeof (smallIDs[0])), small, "small");

        check (ok, "hierarchy at " + where + ": tiers are " + juce::String (hero) + "/"
                       + juce::String (large) + "/" + juce::String (medium) + "/"
                       + juce::String (small) + " px (hero/large/medium/small)");
        check (hero >= large + 20 && large >= medium + 8 && medium >= small + 8,
               "hierarchy at " + where + ": deltas are obvious (hero >= large+20, large >= medium+8, "
                   "medium >= small+8)");
    };

    checkTiers ("1120x640", 96, 72, 60, 48);

    // Exactly the four heroes, all larger than every non-hero dial.
    int heroCount = 0;
    bool heroesMatch = true;
    for (auto* c : all)
        if (auto* s = dynamic_cast<juce::Slider*> (c))
            if (s->getProperties().getWithDefault ("tier", "") == "hero")
            {
                ++heroCount;
                bool known = false;
                for (const char* id : heroIDs)
                    known = known || s->getComponentID() == id;
                if (! known)
                {
                    check (false, "hierarchy: unexpected hero '" + s->getComponentID() + "'");
                    heroesMatch = false;
                }
            }
    check (heroCount == 4 && heroesMatch,
           "hierarchy: exactly four heroes (Speed, Refractor, Cutoff, Blur)");

    int largestNonHero = 0;
    for (auto* c : all)
        if (auto* s = dynamic_cast<juce::Slider*> (c))
            if (s->getProperties().getWithDefault ("tier", "") != "hero")
                largestNonHero = juce::jmax (largestNonHero,
                                             juce::jmin (s->getWidth(), s->getHeight()));
    check (knobSize ("speed") > largestNonHero && knobSize ("blurAmount") > largestNonHero,
           "hierarchy: every hero is larger than every non-hero dial");
    check (knobSize ("speed") == 2 * knobSize ("seed") && knobSize ("speed") == 96,
           "hierarchy: small = hero / 2 exactly (48 = 96 / 2)");

    //======================================================================
    // 4e. Arc properties and knob style (task 20).
    struct ArcSpec { const char* id; float from; };
    const ArcSpec arcSpecs[] = {
        { "speed", 0.5f }, { "pitch", 0.5f }, { "formantSemis", 0.5f },
        { "cloneShift", 0.5f }, { "gain", 0.5f }, { "balance", 0.5f },
        { "spectralTilt", 0.5f }, { "blurTension", 0.5f },
        { "sineLimiterThreshold", 1.0f },
        { "residual", 0.0f }, { "cutoff", 0.0f }, { "blurAmount", 0.0f },
        { "refractor", 0.0f }, { "mix", 0.0f }, { "phaseDecorrelation", 0.0f },
        { "cloneAmount", 0.0f }, { "combSweep", 0.0f }, { "blurWidth", 0.0f },
        { "pluckAmount", 0.0f }, { "combNotches", 0.0f }, { "combRate", 0.0f },
        { "cloneSpread", 0.0f }
    };

    bool arcsOk = true;
    for (const auto& spec : arcSpecs)
    {
        auto* s = knobOf (spec.id);
        if (s == nullptr || std::abs (UiKnob::arcFrom (*s) - spec.from) > 1.0e-4f)
        {
            check (false, juce::String ("arc: '") + spec.id + "' arcFrom is "
                              + (s != nullptr ? juce::String (UiKnob::arcFrom (*s), 3)
                                              : juce::String ("<no slider>"))
                              + ", expected " + juce::String (spec.from, 3));
            arcsOk = false;
        }
    }
    check (arcsOk, "arc: every arcFrom value matches the meaningful-floor table");

    auto* seedSlider = knobOf ("seed");
    check (seedSlider != nullptr && ! UiKnob::drawsArc (*seedSlider)
               && (bool) seedSlider->getProperties().getWithDefault ("noArc", false),
           "arc: Seed draws no arc (noArc)");

    bool otherArcs = true;
    for (auto* c : all)
        if (auto* s = dynamic_cast<juce::Slider*> (c))
            if (s->getComponentID() != "seed" && ! UiKnob::drawsArc (*s))
                otherArcs = false;
    check (otherArcs, "arc: only Seed suppresses its arc");

    // At the floor the arc is empty, not a full ring (checked through the
    // parameter position and the same helper the LookAndFeel uses).
    restoreDefaults();
    auto paramPos = [&] (const char* id) -> float
    {
        auto* p = proc.apvts.getParameter (id);
        return p != nullptr ? p->getValue() : -1.0f;   // getValue() is already 0..1
    };
    int arcChecks = 0;
    bool floorOk = true;
    for (const auto& spec : arcSpecs)
    {
        auto* s = knobOf (spec.id);
        if (s == nullptr)
            continue;
        const bool expectVisible = std::abs (paramPos (spec.id) - spec.from) > 1.0e-3f;
        const bool visible = UiKnob::hasVisibleArc (*s);
        if (visible != expectVisible)
        {
            check (false, juce::String ("arc: '") + spec.id + "' visible-arc state is "
                              + (visible ? "on" : "off") + ", expected "
                              + (expectVisible ? "on" : "off"));
            floorOk = false;
        }
        ++arcChecks;
    }
    check (floorOk && arcChecks > 0,
           "arc: at the floor the arc is empty (and fills from the floor otherwise)");

    auto* limiter = knobOf ("sineLimiterThreshold");
    if (limiter != nullptr)
    {
        setValue ("sineLimiterThreshold", -40.0f);
        pump();
        check (std::abs (UiKnob::arcFrom (*limiter) - 1.0f) < 1.0e-4f
                   && UiKnob::hasVisibleArc (*limiter)
                   && paramPos ("sineLimiterThreshold") < 1.0f,
               "arc: Sine Limiter is inverted (0 dB at the right, fills leftwards)");
        restoreDefaults();
    }
    else
    {
        check (false, "arc: Sine Limiter slider exists");
    }

    // Hero style: white disc + black marker + magenta arc, no ring.
    bool heroStyleOk = true;
    for (const char* id : heroIDs)
    {
        auto* s = knobOf (id);
        if (s == nullptr
            || ! (bool) s->getProperties().getWithDefault ("heroStyle", false)
            || UiKnob::discColour (*s) != juce::Colours::white
            || UiKnob::markerColour (*s) != juce::Colours::black
            || UiKnob::arcColour (*s) != UiTheme::accent
            || s->getProperties().contains ("heroRing"))
        {
            check (false, juce::String ("hero style: '") + id
                              + "' is not white-disc / black-marker / magenta-arc / no-ring");
            heroStyleOk = false;
        }
    }
    check (heroStyleOk, "hero style: white disc, black marker, magenta arc, no hero ring");

    bool tierStyleOk = true;
    for (const char* id : largeIDs)
    {
        auto* s = knobOf (id);
        if (s == nullptr || UiKnob::discColour (*s) != UiTheme::panel
            || UiKnob::markerColour (*s) != UiTheme::accent
            || UiKnob::arcColour (*s) != UiTheme::accent
            || (bool) s->getProperties().getWithDefault ("heroStyle", false))
            tierStyleOk = false;
    }
    for (const char* id : mediumIDs)
    {
        auto* s = knobOf (id);
        if (s == nullptr || UiKnob::discColour (*s) != UiTheme::panel
            || UiKnob::markerColour (*s) != UiTheme::accent
            || UiKnob::arcColour (*s) != UiTheme::accent)
            tierStyleOk = false;
    }
    for (const char* id : smallIDs)
    {
        auto* s = knobOf (id);
        if (s == nullptr || UiKnob::discColour (*s) != UiTheme::panel
            || UiKnob::markerColour (*s) != UiTheme::accentWhite
            || UiKnob::arcColour (*s) != UiTheme::accentWhite)
            tierStyleOk = false;
    }
    check (tierStyleOk, "accent: small dials white, medium/large dials magenta (dark disc)");
    check (UiTheme::accent != juce::Colour (0xff7bd34f),
           "accent: the old green is gone");

    //======================================================================
    // 4f. Pluck choice names (IDs/indices/engine unchanged; display only).
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
            proc.apvts.getParameter ("pluckCurve")))
    {
        check (choice->choices == juce::StringArray { "Plucked 1/h", "Bloom linear" },
               "pluck: choices are 'Plucked 1/h' / 'Bloom linear'");
    }
    else
    {
        check (false, "pluck: 'pluckCurve' is a choice parameter");
    }
    if (auto* combo = dynamic_cast<juce::ComboBox*> (findControl ("pluckCurve")))
    {
        check (combo->getNumItems() == 2
                   && combo->getItemText (0) == "Plucked 1/h"
                   && combo->getItemText (1) == "Bloom linear",
               "pluck: ComboBox items are 'Plucked 1/h' / 'Bloom linear'");
        check (combo->getTooltip().contains ("tau(h)")
                   && combo->getTooltip().contains ("min(h,8)")
                   && combo->getTooltip().containsIgnoreCase ("exponential"),
               "pluck: tooltip states the hyperbolic/linear time constants");
    }
    else
    {
        check (false, "pluck: 'pluckCurve' is a ComboBox");
    }

    //======================================================================
    // 4g. Group cards (task 21): nine visible headers, every control in
    //     exactly one group, the four heroes in their groups, and no card /
    //     control overlap or clipping at every contract size.
    struct GroupSpec
    {
        const char* id;
        const char* title;
        std::vector<const char*> controls;
    };

    const std::vector<GroupSpec> groupSpecs {
        { "group_motion",   "MOTION",   { "speed", "pitch" } },
        { "group_tonal",    "TONAL",    { "formantSemis", "refractor", "release",
                                          "pluckAmount", "pluckCurve" } },
        { "group_texture",  "TEXTURE",  { "residual", "phaseDecorrelation" } },
        { "group_clone",    "CLONE",    { "cloneAmount", "cloneShift", "cloneSpread" } },
        { "group_comb",     "COMB",     { "combSweep", "combNotches", "combRate" } },
        { "group_blur",     "BLUR",     { "blurAmount", "blurWidth", "blurTension" } },
        { "group_spectral", "SPECTRAL", { "cutoff", "balance", "spectralTilt",
                                          "sineLimiterThreshold" } },
        { "group_engine",   "ENGINE",   { "bankSize", "fftSize", "interpolationMode",
                                          "seed" } },
        { "group_output",   "OUTPUT",   { "enabled", "mix", "gain" } },
    };

    int headersOkCount = 0;
    for (const auto& spec : groupSpecs)
    {
        auto* group = findById (all, spec.id);
        check (group != nullptr && group->isVisible(),
               juce::String ("group: '") + spec.id + "' exists and is visible");

        auto* header = findById (all, juce::String (spec.id) + "_header");
        auto* headerLabel = dynamic_cast<juce::Label*> (header);
        const bool headerOk = group != nullptr && headerLabel != nullptr
                           && headerLabel->isVisible()
                           && headerLabel->getText() == spec.title;
        check (headerOk, juce::String ("group: '") + spec.id + "' header reads '"
                             + spec.title + "'");
        if (headerOk)
            ++headersOkCount;

        if (group != nullptr)
            for (const char* controlID : spec.controls)
            {
                auto* control = findControl (controlID);
                check (control != nullptr && group->isParentOf (control),
                       juce::String ("group: '") + controlID + "' belongs to '"
                           + spec.id + "'");
            }
    }
    check (headersOkCount == (int) groupSpecs.size(),
           "group: all " + juce::String ((int) groupSpecs.size())
               + " group headers exist with their exact names");

    // Every parameter control belongs to exactly one group (and to no
    // unexpected parent tree).
    int membershipsOk = 0;
    bool membershipUnique = true;
    for (auto* p : proc.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr)
            continue;
        auto* control = findControl (ranged->getParameterID());
        if (control == nullptr)
            continue;
        int groupsContaining = 0;
        for (const auto& spec : groupSpecs)
            if (auto* group = findById (all, spec.id))
                if (group->isParentOf (control))
                    ++groupsContaining;
        if (groupsContaining != 1)
        {
            check (false, "group: control '" + ranged->getParameterID() + "' is in "
                              + juce::String (groupsContaining) + " groups (expected 1)");
            membershipUnique = false;
        }
        else
            ++membershipsOk;
    }
    check (membershipUnique && membershipsOk == paramCount,
           "group: every one of the " + juce::String (membershipsOk)
               + " parameter controls belongs to exactly one group");

    // The four heroes live in their functional groups.
    struct HeroGroup { const char* control; const char* group; };
    const HeroGroup heroGroups[] = {
        { "speed", "group_motion" },
        { "refractor", "group_tonal" },
        { "cutoff", "group_spectral" },
        { "blurAmount", "group_blur" },
    };
    bool heroesInGroups = true;
    for (const auto& hg : heroGroups)
    {
        auto* group = findById (all, hg.group);
        auto* control = findControl (hg.control);
        if (group == nullptr || control == nullptr || ! group->isParentOf (control))
        {
            check (false, juce::String ("group: hero '") + hg.control + "' is not in '"
                              + hg.group + "'");
            heroesInGroups = false;
        }
    }
    check (heroesInGroups,
           "group: the four heroes are in MOTION/TONAL/SPECTRAL/BLUR");

    auto checkGroups = [&] (const juce::String& where)
    {
        auto* waveformC = findControl ("waveform");
        auto* spectroC = findControl ("spectrograph");
        auto* dialZoneC = findById (all, "dial_zone");
        std::vector<juce::Component*> cards;
        bool cardsOk = true, headersVisible = true, contentsOk = true;

        for (const auto& spec : groupSpecs)
        {
            auto* group = findById (all, spec.id);
            if (group == nullptr)
            {
                cardsOk = false;
                continue;
            }
            cards.push_back (group);

            const auto bounds = group->getBounds();   // dial-zone-local
            if (! group->isVisible() || bounds.isEmpty()
                || dialZoneC == nullptr || ! dialZoneC->isVisible()
                || ! dialZoneC->getLocalBounds().contains (bounds)
                || (waveformC != nullptr && group->getScreenBounds().getY()
                                               < waveformC->getScreenBounds().getBottom())
                || (spectroC != nullptr && group->getScreenBounds().getRight()
                                              > spectroC->getScreenBounds().getX()))
            {
                check (false, "group geometry at " + where + ": '" + spec.id
                                  + "' is not inside the control zone");
                cardsOk = false;
            }

            auto* header = findById (all, juce::String (spec.id) + "_header");
            auto* headerLabel = dynamic_cast<juce::Label*> (header);
            if (header == nullptr || headerLabel == nullptr || ! header->isVisible()
                || header->getHeight() < 8
                || headerLabel->getFont().getHeight() < 8.0f
                || ! group->getLocalBounds().contains (header->getBounds()))
            {
                check (false, "group geometry at " + where + ": '" + spec.id
                                  + "' header is missing, clipped or too small");
                headersVisible = false;
            }

            for (int i = 0; i < group->getNumChildComponents(); ++i)
            {
                auto* child = group->getChildComponent (i);
                if (child == nullptr || ! child->isVisible())
                    continue;
                if (child->getWidth() <= 0 || child->getHeight() <= 0
                    || ! group->getLocalBounds().contains (child->getBounds()))
                {
                    check (false, "group geometry at " + where + ": '" + spec.id
                                      + "' clips child '"
                                      + child->getComponentID() + "'");
                    contentsOk = false;
                }
            }
        }

        bool noCardOverlap = true;
        for (size_t i = 0; i < cards.size(); ++i)
            for (size_t j = i + 1; j < cards.size(); ++j)
                if (cards[i]->getBounds().intersects (cards[j]->getBounds()))
                {
                    check (false, "group geometry at " + where + ": cards '"
                                      + cards[i]->getComponentID() + "' and '"
                                      + cards[j]->getComponentID() + "' overlap");
                    noCardOverlap = false;
                }

        check (cardsOk, "group geometry at " + where
                            + ": all nine cards are inside the control zone");
        check (headersVisible, "group geometry at " + where
                                   + ": all nine headers are visible and legible");
        check (contentsOk, "group geometry at " + where
                               + ": no card clips a control or label");
        check (noCardOverlap, "group geometry at " + where + ": no two group cards overlap");
    };

    editor->setSize (1120, 640);
    checkGroups ("1120x640");

    // Restore defaults after the value/choice probes (snapshots show defaults).
    restoreDefaults();

    //======================================================================
    // 5. Geometry: displays plus in-bounds, circular, non-overlapping controls.
    auto* spectro = findControl ("spectrograph");
    auto* waveform = findControl ("waveform");
    check (spectro != nullptr && spectro->isVisible(), "geometry: spectrograph exists and is visible");
    check (waveform != nullptr && waveform->isVisible(), "geometry: waveform exists and is visible");

    auto checkDisplays = [&] (const juce::String& where, bool atMinimum)
    {
        if (spectro == nullptr || waveform == nullptr)
            return;
        const float waveHpct = 100.0f * (float) waveform->getHeight() / (float) editor->getHeight();
        const float waveWpct = 100.0f * (float) waveform->getWidth() / (float) editor->getWidth();
        const float specWpct = 100.0f * (float) spectro->getWidth() / (float) editor->getWidth();
        const float specHpct = 100.0f * (float) spectro->getHeight() / (float) editor->getHeight();

        if (atMinimum)
        {
            // The approved 800x450 baseline: waveform 22 % tall, spectrograph
            // 15 % wide. Above the minimum the displays absorb all extra space.
            check (waveHpct >= 20.0f && waveHpct <= 23.0f,
                   "displays at " + where + ": waveform height " + juce::String (waveHpct, 2)
                       + " % of editor (22 % baseline, >=20)");
            check (specWpct >= 14.0f && specWpct <= 18.0f,
                   "displays at " + where + ": spectrograph width " + juce::String (specWpct, 2)
                       + " % of editor (15 % baseline, 14-18)");
        }
        else
        {
            check (waveHpct >= 20.0f,
                   "displays at " + where + ": waveform height " + juce::String (waveHpct, 2)
                       + " % of editor (>=20)");
            check (specWpct >= 14.0f,
                   "displays at " + where + ": spectrograph width " + juce::String (specWpct, 2)
                       + " % of editor (>=15 baseline)");
        }
        check (waveWpct >= 40.0f,
               "displays at " + where + ": waveform width " + juce::String (waveWpct, 2)
                   + " % of editor (>=40)");
        check (specHpct >= 90.0f,
               "displays at " + where + ": spectrograph height " + juce::String (specHpct, 2)
                   + " % of editor (>=90)");
        check (spectro->getX() > waveform->getRight(),
               "displays at " + where + ": spectrograph is right of the waveform");
    };

    editor->setSize (1120, 640);
    checkDisplays ("1120x640", false);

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
        if (! (w >= 48 && h >= 48 && ratio >= 0.85f))
        {
            check (false, "geometry: knob '" + s->getComponentID() + "' is "
                              + juce::String (w) + "x" + juce::String (h));
            knobsOk = false;
        }
    }
    check (knobsOk && knobCount > 0,
           "geometry: " + juce::String (knobCount) + " rotary knobs are >=48 px and ~square at 1120x640 (min "
               + juce::String (minKnob) + " px)");

    auto checkNoOverlap = [&] (const juce::String& where)
    {
        std::vector<juce::Component*> interactive;
        for (auto* c : all)
            if (c->isVisible()
                && (dynamic_cast<juce::Slider*> (c) != nullptr
                    || dynamic_cast<juce::ComboBox*> (c) != nullptr
                    || dynamic_cast<juce::ToggleButton*> (c) != nullptr))
                interactive.push_back (c);

        bool overlapOk = true;
        for (size_t i = 0; i < interactive.size(); ++i)
            for (size_t j = i + 1; j < interactive.size(); ++j)
                if (interactive[i]->getScreenBounds().intersects (interactive[j]->getScreenBounds()))
                {
                    check (false, "geometry at " + where + ": controls '"
                                      + interactive[i]->getComponentID() + "' and '"
                                      + interactive[j]->getComponentID() + "' overlap");
                    overlapOk = false;
                }
        check (overlapOk, "geometry at " + where + ": no two interactive controls overlap");
    };
    checkNoOverlap ("1120x640");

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

    // Same contract at the minimum and a large size; the min-window tier
    // hierarchy is pinned explicitly.
    bool otherSizesOk = true;
    for (const auto size : { std::pair<int, int> { 800, 450 }, std::pair<int, int> { 1600, 900 } })
    {
        editor->setSize (size.first, size.second);
        checkDisplays (juce::String (size.first) + "x" + juce::String (size.second),
                       size.first == 800);
        checkGroups (juce::String (size.first) + "x" + juce::String (size.second));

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
            const int floor = 48;
            if (w < floor || h < floor
                || (float) juce::jmin (w, h) / (float) juce::jmax (1, juce::jmax (w, h)) < 0.85f)
            {
                otherSizesOk = false;
                check (false, "geometry: knob '" + s->getComponentID() + "' is "
                                  + juce::String (w) + "x" + juce::String (h) + " at "
                                  + juce::String (size.first) + "x" + juce::String (size.second));
            }
        }
        checkNoOverlap (juce::String (size.first) + "x" + juce::String (size.second));

        if (size.first == 800 || size.first == 1600)
            checkTiers (juce::String (size.first) + "x" + juce::String (size.second),
                        96, 72, 60, 48);
    }
    check (otherSizesOk, "geometry: 800x450 and 1600x900 are in-bounds with circular knobs "
                         "(>=48 px at every size; the dials never grow with the window)");
    check (knobSize ("speed") == 96 && knobSize ("seed") == 48,
           "hierarchy: fixed pixel zone - dials are 96/48 at 1600x900 too");

    //======================================================================
    // 5b. Fixed dial zone (task 21 final). The 800x450 control region is the
    //     approved baseline: 658x305 px with identical cards/dials at every
    //     larger size. All extra width/height goes to the displays; the
    //     waveform above and spectrograph right touch the zone with the
    //     baseline 6 px gutter, so no dead space appears.
    auto* dialZone = findById (all, "dial_zone");
    check (dialZone != nullptr && dialZone->isVisible(),
           "dial zone: exists and is visible");
    if (dialZone != nullptr)
    {
        constexpr int kDialW = 658, kDialH = 305, kPad = 8, kGap = 6;
        constexpr int kHeader = 24;

        struct RectItem { juce::String id; juce::Rectangle<int> rect; };
        std::vector<RectItem> baseDials, baseCards;

        auto captureBaseline = [&] ()
        {
            baseDials.clear();
            baseCards.clear();
            for (auto* c : all)
                if (auto* s = dynamic_cast<juce::Slider*> (c))
                    baseDials.push_back ({ s->getComponentID(),
                                           dialZone->getLocalArea (s, s->getLocalBounds()) });
            for (const auto& spec : groupSpecs)
                if (auto* g = findById (all, spec.id))
                    baseCards.push_back ({ spec.id, g->getBounds() });
        };

        auto compareBaseline = [&] (const juce::String& where)
        {
            bool ok = true;
            for (const auto& item : baseDials)
            {
                auto* s = dynamic_cast<juce::Slider*> (findControl (item.id));
                const auto r = s != nullptr
                             ? dialZone->getLocalArea (s, s->getLocalBounds())
                             : juce::Rectangle<int>();
                if (s == nullptr || r != item.rect)
                {
                    check (false, "dial zone at " + where + ": dial '" + item.id
                                      + "' moved or resized");
                    ok = false;
                }
            }
            for (const auto& item : baseCards)
            {
                auto* g = findById (all, item.id);
                if (g == nullptr || g->getBounds() != item.rect)
                {
                    check (false, "dial zone at " + where + ": card '" + item.id
                                      + "' moved or resized");
                    ok = false;
                }
            }
            check (ok, "dial zone at " + where
                           + ": every dial and group card keeps its baseline size/position");
        };

        editor->setSize (800, 450);
        captureBaseline();
        check (dialZone->getWidth() == kDialW && dialZone->getHeight() == kDialH,
               "dial zone at 800x450: fixed 658x305 px baseline");
        check (dialZone->getX() == kPad && dialZone->getBottom() == 450 - kPad,
               "dial zone at 800x450: anchored bottom-left (8 px inset)");
        check (waveform != nullptr && waveform->getWidth() == dialZone->getWidth()
                   && waveform->getBottom() + kGap == dialZone->getY(),
               "dial zone at 800x450: waveform sits directly above (6 px gutter)");
        check (spectro != nullptr && spectro->getX() == dialZone->getRight() + kGap
                   && spectro->getY() == kPad && spectro->getBottom() == 450 - kPad,
               "dial zone at 800x450: spectrograph sits directly right (6 px gutter)");

        int prevWaveH = waveform != nullptr ? waveform->getHeight() : 0;
        int prevSpecW = spectro != nullptr ? spectro->getWidth() : 0;
        int prevSpecH = spectro != nullptr ? spectro->getHeight() : 0;

        for (const auto size : { std::pair<int, int> { 1120, 640 },
                                 std::pair<int, int> { 1600, 900 } })
        {
            editor->setSize (size.first, size.second);
            const auto where = juce::String (size.first) + "x" + juce::String (size.second);

            check (dialZone->getWidth() == kDialW && dialZone->getHeight() == kDialH,
                   "dial zone at " + where + ": still 658x305 px");
            check (dialZone->getX() == kPad && dialZone->getBottom() == size.second - kPad,
                   "dial zone at " + where + ": anchored bottom-left (8 px inset)");
            check (waveform != nullptr
                       && waveform->getX() == dialZone->getX()
                       && waveform->getWidth() == dialZone->getWidth()
                       && waveform->getY() == kPad + kHeader
                       && waveform->getBottom() + kGap == dialZone->getY(),
                   "dial zone at " + where + ": no gap between waveform and dials");
            check (spectro != nullptr
                       && spectro->getX() == dialZone->getRight() + kGap
                       && spectro->getY() == kPad
                       && spectro->getBottom() == size.second - kPad
                       && spectro->getRight() == size.first - kPad,
                   "dial zone at " + where + ": no gap between dials and spectrograph");

            compareBaseline (where);

            check (waveform != nullptr && spectro != nullptr
                       && waveform->getHeight() > prevWaveH
                       && spectro->getWidth() > prevSpecW
                       && spectro->getHeight() > prevSpecH,
                   "displays at " + where + ": waveform/spectrograph grew with the window");
            check (waveform != nullptr
                       && waveform->getHeight() + kHeader + 2 * kPad + kGap + kDialH
                              == size.second,
                   "dial zone at " + where + ": left column fully used (no dead space)");

            prevWaveH = waveform != nullptr ? waveform->getHeight() : prevWaveH;
            prevSpecW = spectro != nullptr ? spectro->getWidth() : prevSpecW;
            prevSpecH = spectro != nullptr ? spectro->getHeight() : prevSpecH;
        }
    }

    editor->setSize (1120, 640);
    restoreDefaults();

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
    // 8. Spectrograph + waveform with real history (task 22). gui_tests does
    //    not run audio by itself, so drive prepareToPlay() + processBlock()
    //    with a deterministic sine to fill the engine input history and the
    //    UI-side wet ring, then paint before asserting.
    editor->setSize (1120, 640);

    auto* wave = dynamic_cast<UiWaveform*> (findControl ("waveform"));
    auto* spec = dynamic_cast<UiSpectrograph*> (findControl ("spectrograph"));
    check (wave != nullptr && spec != nullptr,
           "task22: waveform/spectrograph expose their display state");
    if (wave == nullptr || spec == nullptr)
    {
        std::printf ("gui_tests: FAIL\n");
        return 1;
    }

    proc.prepareToPlay (48000.0, 512);
    constexpr double kTestSampleRate = 48000.0;
    constexpr int kTestBlock = 512;
    double phase = 0.0;
    double elapsed = 0.0;   // slow amplitude modulation so the waveform has an envelope

    // Deterministic harmonic tone (fundamental + 7 falling harmonics) so the
    // spectrograph shows several partial bands, not a single line.
    auto processTone = [&] (double freq, double seconds, float amp)
    {
        const double twoPi = juce::MathConstants<double>::twoPi;
        const double inc = twoPi * freq / kTestSampleRate;
        const int blocks = (int) ((seconds * kTestSampleRate) / (double) kTestBlock);
        juce::AudioBuffer<float> buf (2, kTestBlock);
        juce::MidiBuffer midi;
        for (int b = 0; b < blocks; ++b)
        {
            const double mod = 0.35 + 0.65 * 0.5
                             * (1.0 + std::sin (twoPi * 0.18 * elapsed + 1.2));
            for (int i = 0; i < kTestBlock; ++i)
            {
                double v = 0.0;
                for (int h = 1; h <= 8; ++h)
                    v += std::sin ((double) h * (phase + inc * (double) i)) / (double) h;
                const float s = amp * (float) (mod * v);
                buf.setSample (0, i, s);
                buf.setSample (1, i, s);
            }
            phase = std::fmod (phase + inc * (double) kTestBlock, twoPi);
            elapsed += (double) kTestBlock / kTestSampleRate;
            proc.processBlock (buf, midi);
        }
    };

    // Short history: warming up, full-buffer mapping, playhead moves.
    processTone (110.0, 0.15, 0.12);
    auto waveImg = paintToImage (*wave);

    auto engineMeta = proc.getEngineSpectrumView();
    check (wave->isWarmingUp(),
           "waveform: WARMING UP while the used history is shorter than 30 s");
    check (wave->getUsedSamples() == engineMeta.writeCount && engineMeta.writeCount > 0,
           "waveform: full-buffer mode maps the whole used history ("
               + juce::String ((double) wave->getUsedSamples(), 0) + " samples)");

    const auto wavePlot = wave->getPlotBounds();
    const auto warmLabel = wave->getWarmingLabelBounds();
    check (warmLabel.getWidth() > 0 && warmLabel.getHeight() > 0
               && wave->getWarmingLabelAlpha() <= 0.5f
               && ! warmLabel.intersects (wavePlot),
           "waveform: faint WARMING UP label (alpha "
               + juce::String (wave->getWarmingLabelAlpha(), 2)
               + ") is inside the header and does not cover the trace");

    // A non-silent input envelope should reach across the mapped used history.
    int aColumns = 0;
    for (int x = 0; x < wavePlot.getWidth(); ++x)
        if (wave->columnHasA (x))
            ++aColumns;
    check (aColumns > wavePlot.getWidth() / 2,
           "waveform: input history fills the mapped width ("
               + juce::String (aColumns) + "/" + juce::String (wavePlot.getWidth())
               + " columns with A)");

    const int playheadBefore = wave->getPlayheadX();
    processTone (110.0, 0.20, 0.12);
    paintToImage (*wave);
    const int playheadAfter = wave->getPlayheadX();
    check (playheadAfter > playheadBefore,
           "waveform: playhead x follows readPos (" + juce::String (playheadBefore)
               + " -> " + juce::String (playheadAfter) + " px)");

    // A/B overlay: toggles, and a column with both signals renders a MIX.
    auto* wetButton = dynamic_cast<juce::Button*> (findControl ("showWet"));
    check (wetButton != nullptr, "waveform: A/B WET overlay toggle exists");
    if (wetButton != nullptr)
    {
        const bool wasOn = wave->getWetOverlayState();
        wetButton->onClick();
        check (wave->getWetOverlayState() != wasOn,
               "waveform: showWet toggles the wet overlay");
    }

    paintToImage (*wave);
    int bothColumn = -1;
    for (int x = 0; x < wavePlot.getWidth(); ++x)
        if (wave->columnHasA (x) && wave->columnHasB (x)
            && std::abs ((wavePlot.getX() + x) - wave->getPlayheadX()) > 4)
        {
            bothColumn = x;
            break;
        }
    check (bothColumn >= 0,
           "waveform: whole-buffer view has a column where both A and B are present");

    if (bothColumn >= 0)
    {
        const auto aCol = wave->columnAColour (bothColumn);
        const auto bCol = wave->columnBColour (bothColumn);
        const auto blend = wave->columnBlendColour (bothColumn);
        check (maxChannelDifference (aCol, blend) > 4
                   && maxChannelDifference (bCol, blend) > 4,
               "waveform: the A/B blend colour differs from both pure colours");

        waveImg = paintToImage (*wave);
        int blendedPixels = 0;
        for (int y = wavePlot.getY(); y < wavePlot.getBottom(); ++y)
        {
            const int px = wavePlot.getX() + bothColumn;
            if (px < 0 || px >= waveImg.getWidth() || y < 0 || y >= waveImg.getHeight())
                continue;
            const auto p = waveImg.getPixelAt (px, y);
            if (maxChannelDifference (p, blend) <= 10)
                ++blendedPixels;
        }
        check (blendedPixels > 0,
               "waveform: a pixel where A and B overlap is a blend, not either pure colour ("
                   + juce::String (blendedPixels) + " px)");
    }

    // Follow: one fixed 1 ms window, playhead centred.
    auto* followButton = dynamic_cast<juce::Button*> (findControl ("followPlayhead"));
    check (followButton != nullptr, "waveform: Follow toggle exists");
    if (followButton != nullptr)
    {
        const bool wasFollowing = wave->getFollowState();
        followButton->onClick();
        paintToImage (*wave);
        check (wave->getFollowState() != wasFollowing,
               "waveform: Follow toggles");
        check (wave->getFollowWindowSamples() == 48,
               "waveform: Follow uses the fixed 1 ms window ("
                   + juce::String (wave->getFollowWindowSamples())
                   + " samples at 48 kHz)");
        const int centre = wavePlot.getX() + wavePlot.getWidth() / 2;
        check (std::abs (wave->getPlayheadX() - centre) <= 1,
               "waveform: Follow keeps the playhead centred (" + juce::String (wave->getPlayheadX())
                   + " vs " + juce::String (centre) + " px)");
        followButton->onClick();   // back to full buffer for the snapshots
        paintToImage (*wave);
    }

    // Spectrograph: non-blank colour display + display-only tilt.
    auto specImg = paintToImage (*spec);
    int hotPixels = 0;
    for (int y = 0; y < specImg.getHeight(); y += 2)
        for (int x = 0; x < specImg.getWidth(); x += 2)
        {
            const auto p = specImg.getPixelAt (x, y);
            if (p.getRed() > 120 && p.getBlue() > 100)
                ++hotPixels;
        }
    check (hotPixels > 4,
           "spectrograph: renders a non-blank magenta/heat display ("
               + juce::String (hotPixels) + " sampled colour pixels)");

    auto* tiltControl = findControl ("displayTilt");
    auto* tiltUp = dynamic_cast<juce::Button*> (findControl ("displayTiltUp"));
    check (tiltControl != nullptr && tiltUp != nullptr,
           "spectrograph: has a display-only tilt control (displayTilt / +/-)");

    const float tiltBefore = spec->getDisplayTilt();
    auto* tiltParam = proc.apvts.getParameter ("spectralTilt");
    const float audioTiltBefore = tiltParam != nullptr ? tiltParam->getValue() : -1.0f;
    const auto specBefore = paintToImage (*spec);
    if (tiltUp != nullptr)
    {
        tiltUp->onClick();
        const auto specAfter = paintToImage (*spec);
        check (std::abs (spec->getDisplayTilt() - tiltBefore) > 0.01f,
               "spectrograph: display tilt changes (" + juce::String (tiltBefore, 1)
                   + " -> " + juce::String (spec->getDisplayTilt(), 1) + " dB/oct)");
        check (tiltParam != nullptr
                   && std::abs (tiltParam->getValue() - audioTiltBefore) < 1.0e-6f,
               "spectrograph: display tilt does NOT write the audio spectralTilt parameter");
        int changed = 0;
        for (int y = 0; y < specBefore.getHeight(); ++y)
            for (int x = 0; x < specBefore.getWidth(); ++x)
                if (specBefore.getPixelAt (x, y) != specAfter.getPixelAt (x, y))
                    ++changed;
        check (changed > 20,
               "spectrograph: changing the display tilt changes the rendered pixels ("
                   + juce::String (changed) + " sampled pixels)");
    }

    // Fill the engine's full 30 s horizon: warming clears.
    engineMeta = proc.getEngineSpectrumView();
    const int64_t capacity = (int64_t) std::ceil (engineMeta.lagMax);
    const int64_t missing = juce::jmax<int64_t> (0, capacity - engineMeta.writeCount);
    processTone (110.0, (double) (missing + 4 * kTestBlock) / kTestSampleRate, 0.12);
    paintToImage (*wave);
    check (! wave->isWarmingUp(),
           "waveform: WARMING UP clears when the 30 s history is full ("
               + juce::String ((double) wave->getUsedSamples(), 0) + " / "
               + juce::String ((double) wave->getCapacitySamples(), 0) + " samples)");

    // Leave the default display state for the user snapshots (input only,
    // whole buffer, display tilt 0) and restore default parameter values.
    if (auto* down = dynamic_cast<juce::Button*> (findControl ("displayTiltDown")))
        while (spec->getDisplayTilt() > 0.01f)
            down->onClick();
    if (wave->getWetOverlayState())
        if (auto* b = dynamic_cast<juce::Button*> (findControl ("showWet")))
            b->onClick();
    if (wave->getFollowState())
        if (auto* b = dynamic_cast<juce::Button*> (findControl ("followPlayhead")))
            b->onClick();
    paintToImage (*wave);
    restoreDefaults();

    //======================================================================
    // 9. Render at the three contract sizes and write advisory PNG snapshots.
    restoreDefaults();

    const struct { int w, h; } sizes[] = { { 800, 450 }, { 1120, 640 }, { 1600, 900 } };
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
