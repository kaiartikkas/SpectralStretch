/*
  gui_tests — headless GUI contract for the fresh SpectralStretch editor
  (task 18).

  No ComponentPeer, no X display: the editor is created directly from the
  processor, sized, laid out and painted into Images. Hard gates:
    1. editor contract (non-null, resizable, 1280x720 default, 960x540 min)
    2. every APVTS parameter has exactly one bound control
    3. control types (Phase Decorrelation / Residual / Release rotary;
       Bank / FFT / Interpolation ComboBox)
    4. combo selection sync for every choice value (incl. bank 512 and
       FFT 32768) — the reported highlight bug
    5. geometry (spectrograph 10-20 % width, >=90 % height, right; knobs
       >=56 px and ~square; no zero-size / out-of-bounds visible child)
    6. no zoom control/component in the waveform area
    7. ASCII-only visible Label/Button/Combo text
    8. snapshots at 960x540 / 1280x720 / 1600x900 (non-blank; advisory PNGs)

  Exit code 0 = all hard gates pass. The PNGs are written to
  build/gui-snapshots/ for the user, never compared pixel-by-pixel.
*/

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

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
