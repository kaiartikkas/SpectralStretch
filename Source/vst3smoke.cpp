/*
  vst3smoke — host-side VST3 smoke test (task 20) + editor tree dump (task 01).

  Loads the freshly built SpectralStretch5.vst3 in-process the way a DAW host
  does (VST3PluginFormat -> createInstanceFromDescription), prepares it,
  renders ~1 s of audio, and runs the exact editor-creation sequence Bitwig
  executes at startup:

      instance->hasEditor()
        -> VST3PluginInstance::tryCreatingView()
        -> plugin-side IPluginViewCreator::createView("editor")
        -> JuceVST3Editor ctor -> ContentWrapperComponent::createEditor()
        -> SpectralStretchAudioProcessor::createEditor()
        -> SpectralStretchEditor ctor            <-- crashed here pre-fix

  Before the task-20 fix the last frame died at
      #0 juce::Rectangle<int>::getWidth()    (Rectangle member of a NULL Component)
      #1 juce::Component::getWidth()
      #2 juce::Component::setBounds(int, int, int, int)
      #3 SpectralStretchEditor::Column::resized()

  This path needs no X display: nothing here creates a ComponentPeer.

  Exit code 0 = the built bundle is host-loadable, renders, and its editor
  construction runs clean. Usage:  vst3smoke <path-to-SpectralStretch5.vst3>
*/

#include <juce_audio_utils/juce_audio_utils.h>

#include "PluginProcessor.h"
#include "UiEditor.h"

#include <cmath>
#include <cstdio>

namespace
{
    int failures = 0;

    void check (bool ok, const char* what)
    {
        std::printf ("%s %s\n", ok ? "ok   : " : "FAIL : ", what);
        if (! ok)
            ++failures;
    }

    double peakOf (const juce::AudioBuffer<float>& buffer, int numSamples, bool& finite)
    {
        double peak = 0.0;
        finite = true;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto* const data = buffer.getReadPointer (ch);
            for (int i = 0; i < numSamples; ++i)
            {
                const double s = data[i];
                if (! std::isfinite (s))
                    finite = false;
                peak = std::max (peak, std::fabs (s));
            }
        }
        return peak;
    }
}

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: vst3smoke <path-to-SpectralStretch5.vst3>\n");
        return 2;
    }

    // Main thread becomes the message thread before any Components are built
    // (the plugin's own JUCE copy does the same lazily, on this thread, when
    // it first needs one).
    (void) juce::MessageManager::getInstance();

    const juce::String bundlePath (argv[1]);
    const double sampleRate   = 48000.0;
    const int blockSize       = 1024;
    const int totalSamples    = (int) sampleRate;    // 1 s

    //======================================================================
    // 1. Discover the bundle, exactly as a host would.
    juce::OwnedArray<juce::PluginDescription> descriptions;
    juce::VST3PluginFormat format;
    format.findAllTypesForFile (descriptions, bundlePath);
    check (descriptions.size() == 1,
           "findAllTypesForFile: exactly one plugin in the bundle");
    if (descriptions.isEmpty())
        return 1;
    const auto& description = *descriptions[0];
    std::printf ("info : %s by %s, v%s\n",
                 description.name.toRawUTF8(),
                 description.manufacturerName.toRawUTF8(),
                 description.version.toRawUTF8());

    //======================================================================
    // 2. Instantiate (host-side AudioPluginInstance over the VST3 COM).
    juce::String error;
    auto instance = format.createInstanceFromDescription (description,
                                                          sampleRate,
                                                          blockSize,
                                                          error);
    check (instance != nullptr,
           instance != nullptr ? "createInstanceFromDescription"
                               : ("createInstanceFromDescription: " + error).toRawUTF8());
    if (instance == nullptr)
        return 1;

    instance->prepareToPlay (sampleRate, blockSize);
    std::printf ("ok   : prepareToPlay (%.0f Hz, block %d)\n", sampleRate, blockSize);

    //======================================================================
    // 3. Render 1 s of a 440 Hz sine (stereo, unit amplitude). The output
    //    must be finite, must be present (the default mix is 100%), and
    //    must not be wildly out of line with the input.
    juce::AudioBuffer<float> audio (2, blockSize);
    juce::MidiBuffer midi;
    double phase = 0.0;
    const double phaseStep = 2.0 * juce::MathConstants<double>::pi * 440.0 / sampleRate;
    double peakOut = 0.0;

    for (int done = 0; done < totalSamples && failures == 0; done += blockSize)
    {
        const int n = std::min (blockSize, totalSamples - done);
        audio.clear();
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
            {
                audio.setSample (ch, i, (float) std::sin (phase));
                phase += phaseStep;
            }

        instance->processBlock (audio, midi);

        bool finite = true;
        const double blockPeak = peakOf (audio, n, finite);
        check (finite, "rendered block is finite");
        peakOut = std::max (peakOut, blockPeak);
    }
    std::printf ("info : peakOut = %.6f\n", peakOut);
    check (peakOut > 0.5 && peakOut <= 1.5,
           "output level sane (signal present; default mix is 100%)");

    //======================================================================
    // 4. The editor-creation path — the exact call sequence Bitwig runs at
    //    startup. Pre-fix this crashed in SpectralStretchEditor's
    //    constructor (setResizeLimits fired a layout pass while the Column
    //    still had no sections, so a null Component was resized).
    //
    //    Deliberately NOT calling instance->createEditor(): that also
    //    builds the host-side VST3PluginWindow, which needs an X display to
    //    attach. The crash under Bitwig was inside the plugin's own editor
    //    construction, which hasEditor()/tryCreatingView() exercises.
    {
        const juce::MessageManagerLock mmLock;
        check (instance->hasEditor() == true,
               "createView path runs clean (editor built and torn down)");
    }

    //======================================================================
    // 5. (task 01) the plugin-side editor's component tree, inspected
    //    directly. This binary compiles the plugin's own sources (see
    //    CMakeLists), so we can hold a handle on the editor — which the
    //    COM path above creates and immediately destroys, never exposing
    //    — and dump/assert its layout at three window sizes.
    //
    //    Direct construction is faithful to the hosted path: the VST3
    //    client's ContentWrapperComponent only ever calls
    //    pluginEditor->setBounds(...) on the editor (juce_audio_plugin_
    //    client_VST3.cpp:2195-2340 in the checkout) and never touches the
    //    editor's children; our layout depends only on the editor's own
    //    bounds. Nothing here creates a ComponentPeer, so it runs headless
    //    (no X display needed).
    //
    //    Note on the gate's `isOnScreen()`: this JUCE 8.0.4 checkout has
    //    no Component::isOnScreen (Label::isTextOnScreen is the closest),
    //    so the equivalent is implemented here: the section is visible,
    //    every ancestor up to the editor is visible, and the section's
    //    bounds (in editor coordinates) intersect the Viewport's
    //    contentHolder — the innermost frame of the paint clip chain.
    {
        SpectralStretchAudioProcessor proc;
        proc.prepareToPlay (sampleRate, blockSize);   // readout/displays pull real engine values
        SpectralStretchEditor editor (proc);
        // Faithful to the hosted path: a real host (VST3 ContentWrapperComponent)
        // makes the editor visible when it installs it into its window. This
        // JUCE 8.0.4 leaves a fresh Component invisible (visibleFlag == 0), so
        // without this the dump below would show `editor visible=NO` — a harness
        // artefact, not a plugin defect (the paint chain paints the root via
        // paintEntireComponent and only gates *children* on visibility).
        editor.setVisible (true);

        const juce::File snapshotDir = (argc > 2) ? juce::File (argv[2])
                                                  : juce::File::getCurrentWorkingDirectory();

        // The two layout nodes we need, by type (public API only).
        auto findViewport = [&] (juce::Component& ed) -> juce::Viewport*
        {
            for (int i = 0; i < ed.getNumChildComponents(); ++i)
                if (auto* vp = dynamic_cast<juce::Viewport*> (ed.getChildComponent (i)))
                    return vp;
            return nullptr;
        };
        auto findGrip = [&] (juce::Component& ed) -> juce::ResizableCornerComponent*
        {
            for (int i = 0; i < ed.getNumChildComponents(); ++i)
                if (auto* rc = dynamic_cast<juce::ResizableCornerComponent*> (ed.getChildComponent (i)))
                    return rc;
            return nullptr;
        };

        // isOnScreen equivalent (see the note above).
        auto onScreen = [&] (juce::Component& c, juce::Component& clip) -> bool
        {
            if (! c.isVisible() || c.getLocalBounds().isEmpty())
                return false;
            for (auto* a = c.getParentComponent(); a != nullptr && a != &editor; a = a->getParentComponent())
                if (! a->isVisible())
                    return false;
            const auto inEditor   = editor.getLocalArea (&c, c.getLocalBounds()).toNearestInt();
            const auto clipEditor = editor.getLocalArea (&clip, clip.getLocalBounds()).toNearestInt();
            return inEditor.intersects (clipEditor);
        };

        auto printComp = [] (int indent, const char* label, juce::Component& c)
        {
            std::printf ("%*s%-14s bounds=(%5d,%5d,%5dx%5d)  visible=%-3s\n",
                         indent, "", label,
                         c.getX(), c.getY(), c.getWidth(), c.getHeight(),
                         c.isVisible() ? "yes" : "NO");
        };

        const struct { int w, h; } sizes[] = { { 420, 560 }, { 560, 760 }, { 900, 900 } };
        const char* const sectionNames[] = {
            "HEADER", "SPECTRUM", "PLAYHEAD", "TIME&PITCH",
            "PARTIALS", "RESIDUAL", "ENVELOPE", "OUTPUT"
        };

        for (const auto& sz : sizes)
        {
            editor.setSize (sz.w, sz.h);

            auto* vp   = findViewport (editor);
            auto* grip = findGrip (editor);

            std::printf ("\ntree : ===== editor %dx%d =====\n", sz.w, sz.h);
            check (editor.getWidth() == sz.w && editor.getHeight() == sz.h,
                   "editor took the requested size");

            // Column + its clip frame. Production layout: the Viewport's
            // contentHolder (the innermost frame of the paint chain) holds
            // the column. The ladder A/B variant (scratch branch) makes the
            // column a direct child of the editor — the clip frame is then
            // the editor itself. (This checkout has no clip-region API at
            // all — pre-ClipRegion JUCE; a child is clipped to its own
            // bounds by paintComponentAndChildren, so the innermost visible
            // ancestor IS the clip frame.)
            juce::Component* holder = nullptr;
            juce::Component* column = nullptr;
            if (vp != nullptr)
            {
                // Viewport child order (checkout juce_Viewport.cpp ctor:159):
                // [0] contentHolder (private; the clip frame), then the bars.
                holder = (vp->getNumChildComponents() > 0)
                         ? vp->getChildComponent (0)
                         : nullptr;
                column = (holder != nullptr && holder->getNumChildComponents() > 0)
                         ? holder->getChildComponent (0)
                         : nullptr;
            }
            else
            {
                for (int i = 0; i < editor.getNumChildComponents(); ++i)
                    if (auto* col = dynamic_cast<SpectralStretchEditor::Column*> (editor.getChildComponent (i)))
                        column = col;
                holder = &editor;
            }
            check (column != nullptr, "column present (Viewport content or direct child)");
            if (column == nullptr)
                continue;

            printComp (2, "editor", editor);
            if (vp != nullptr)
            {
                printComp (2, "viewport", *vp);
                if (holder != nullptr)
                    printComp (4, "contentHolder", *holder);
                // ScrollBar/Viewport public API of this JUCE 8.0.4 checkout
                // (no getMinimum/getMaximum/getVisibleArea — those are newer).
                auto& vbar = vp->getVerticalScrollBar();
                const auto vArea = vp->getViewArea();
                std::printf ("%*s%-14s visible=%-3s  range=[%.0f..%.0f]  viewStart=%.0f  thickness=%d\n",
                             4, "", "v-scrollbar",
                             vbar.isVisible() ? "yes" : "no",
                             vbar.getMinimumRangeLimit(), vbar.getMaximumRangeLimit(),
                             vbar.getCurrentRangeStart(), vp->getScrollBarThickness());
                std::printf ("%*s%-14s (%d,%d,%dx%d)\n",
                             4, "", "viewArea",
                             vArea.getX(), vArea.getY(), vArea.getWidth(), vArea.getHeight());
            }
            printComp (6, "column", *column);

            check (column->getLocalBounds().isEmpty() == false,
                   "column non-empty");
            check (column->getHeight() >= SpectralStretchEditor::getContentMinHeight(),
                   "column >= the 992px content minimum");

            for (int i = 0; i < SpectralStretchEditor::numSections; ++i)
            {
                auto& s = editor.getSection (i);
                printComp (8, sectionNames[i], s);
            }
            {
                bool allOk = true;
                for (int i = 0; i < SpectralStretchEditor::numSections; ++i)
                {
                    auto& s = editor.getSection (i);
                    const auto inEditor = editor.getLocalArea (&s, s.getLocalBounds());
                    allOk &= (s.getLocalBounds().isEmpty() == false)
                             && (inEditor.getX() >= 0)
                             && (inEditor.getRight() <= sz.w)
                             && (inEditor.getY() >= 0);
                }
                check (allOk, "all 8 sections non-zero and inside the editor");
            }

            auto* spec = editor.getSpectrumSlot().getInstalled();
            auto* play = editor.getPlayheadSlot().getInstalled();
            check (spec != nullptr && spec->getLocalBounds().isEmpty() == false,
                   "SPECTRUM display installed and non-zero");
            check (play != nullptr && play->getLocalBounds().isEmpty() == false,
                   "PLAYHEAD display installed and non-zero");

            if (sz.w == 560 && sz.h == 760)
            {
                check (onScreen (editor.getSection (0), *holder),
                       "HEADER on-screen at 560x760");
                check (onScreen (editor.getSection (1), *holder),
                       "SPECTRUM on-screen at 560x760");
                check (onScreen (editor.getSection (2), *holder),
                       "PLAYHEAD on-screen at 560x760");
                check (onScreen (editor.getSection (3), *holder),
                       "TIME & PITCH (first control section) on-screen at 560x760");
            }

            // The grip (task 01 fix B): a ResizableCornerComponent child of
            // the editor, 18x18 bottom-right. Diagnostic for now — after
            // the fix this is expected to be absent (see final report).
            if (grip != nullptr)
            {
                printComp (2, "grip", *grip);
                std::printf ("tree : grip PRESENT (ResizableCornerComponent) — "
                             "plugin-side resize path active\n");
            }
            else
            {
                std::printf ("tree : grip ABSENT — no plugin-side resize path\n");
            }
        }

        // Snapshot PNGs (task 01 ladder step 4): pure software paint of the
        // whole tree into an Image — no peer, no display needed.
        // saveAsPng() does not exist in this JUCE 8.0.4 checkout —
        // PNGImageFormat is the public API here.
        auto savePng = [&] (juce::Component& c, juce::File f, int w, int h)
        {
            c.setSize (w, h);
            const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
            auto out = f.createOutputStream();
            juce::PNGImageFormat fmt;
            return img.isValid() && out != nullptr && fmt.writeImageToStream (img, *out);
        };
        check (savePng (editor, snapshotDir.getChildFile ("ui-snapshot-560x760.png"), 560, 760),
               ("snapshot PNG written (560x760): " + snapshotDir.getChildFile ("ui-snapshot-560x760.png").getFullPathName()).toRawUTF8());
        check (savePng (editor, snapshotDir.getChildFile ("ui-snapshot-900x900.png"), 900, 900),
               ("snapshot PNG written (900x900): " + snapshotDir.getChildFile ("ui-snapshot-900x900.png").getFullPathName()).toRawUTF8());
    }

    std::printf (failures == 0 ? "vst3smoke: PASS\n" : "vst3smoke: FAIL\n");
    return failures == 0 ? 0 : 1;
}
