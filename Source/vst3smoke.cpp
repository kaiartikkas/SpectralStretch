/*
  vst3smoke — host-side VST3 smoke test (task 20) + default-UI phase (task 00).

  Loads the freshly built SpectralStretch6.vst3 in-process the way a DAW host
  does (VST3PluginFormat -> createInstanceFromDescription), prepares it,
  round-trips a parameter, renders ~1 s of audio, and runs the editor-
  creation sequence a host executes at startup:

      instance->hasEditor()
        -> VST3PluginInstance::tryCreatingView()
        -> plugin-side IPluginViewCreator::createView("editor")

  This fork ships NO custom UI (task 00): the processor's createEditor()
  returns nullptr and hasEditor() returns false, so the plugin-side
  createView() path refuses to make a view (checked before constructing
  anything) and the host is left with "no editor" — exactly the situation
  Bitwig handles by showing its own default parameter editor. The last
  phase below asserts that contract directly and, as the meaningful
  headless-safe invariant for the standalone-side fallback, builds and
  sizes JUCE's default parameter-list editor (GenericAudioProcessorEditor,
  the same class the Standalone wrapper falls back to when hasEditor()
  is false).

  Nothing here creates a ComponentPeer, so it runs headless (no X display).

  Exit code 0 = the built bundle is host-loadable, renders, and reports no
  editor cleanly. Usage:  vst3smoke <path-to-SpectralStretch6.vst3>
*/

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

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
        std::fprintf (stderr, "usage: vst3smoke <path-to-SpectralStretch6.vst3>\n");
        return 2;
    }

    // Main thread becomes the message thread before any Components are built
    // (the default editor's parameter widgets use a Timer).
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
    // 2b. Parameter round-trip (host writes via the parameter object, the
    //     plugin stores it, the host reads it back) — the same path Bitwig
    //     uses. Values are the host's normalised 0..1 range.
    const auto& params = instance->getParameters();
    check (params.size() > 0,
           "plugin exposes its parameter list");
    if (params.size() > 0)
    {
        auto* const param = params[0];
        const float original = param->getValue();
        const float newValue = 0.4f;
        param->setValueNotifyingHost (newValue);
        const float readBack = param->getValue();
        check (std::fabs (readBack - newValue) <= 1e-4f,
               "parameter round-trip (set -> get)");
        param->setValueNotifyingHost (original);   // restore before rendering
        check (std::fabs (param->getValue() - original) <= 1e-4f,
               "parameter restore round-trip");
    }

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
    // 4. The editor-creation path — the call sequence a host runs at
    //    startup. The fork ships no custom editor (task 00): the
    //    plugin-side createView() checks hasEditor() FIRST and returns
    //    nullptr without constructing anything, so the host-side
    //    tryCreatingView() sees "no editor" and the host (Bitwig) shows
    //    its own default parameter UI. That is the invariant we assert:
    //    no view is offered, and the path runs clean.
    {
        const juce::MessageManagerLock mmLock;
        check (instance->hasEditor() == false,
               "no custom editor offered (host shows its own default UI)");
    }

    //======================================================================
    // 5. (task 00) the default-UI contract, directly. The processor (this
    //    binary compiles the plugin's own sources, see CMakeLists) must
    //    report "no editor" and createEditor() must return nullptr —
    //    consistent, so AudioProcessor::createEditorIfNeeded's jassert
    //    holds. Then build the very editor the standalone wrapper falls
    //    back to (Standalone/juce_StandaloneFilterWindow.h:
    //    `hasEditor() ? createEditorIfNeeded()
    //                  : new GenericAudioProcessorEditor (proc)`), and
    //    verify it is non-null with non-zero bounds and one widget per
    //    parameter. Nothing here creates a ComponentPeer, so it runs
    //    headless.
    {
        const juce::MessageManagerLock mmLock;
        SpectralStretchAudioProcessor proc;

        check (proc.hasEditor() == false,
               "processor reports no custom editor (hasEditor() == false)");
        check (proc.createEditor() == nullptr,
               "createEditor() returns nullptr (consistent with hasEditor())");

        const int numParams = proc.getParameters().size();
        check (numParams > 0,
               "processor exposes its parameter list");
        auto defaultEditor = std::make_unique<juce::GenericAudioProcessorEditor> (proc);

        defaultEditor->setSize (420, 600);
        check (defaultEditor->getWidth() > 0 && defaultEditor->getHeight() > 0,
               "default editor takes a non-zero size");

        // This JUCE 8.0.4's GenericAudioProcessorEditor is a TreeView-based
        // parameter list: one child (the TreeView) whose root item holds one
        // entry per automatable parameter.
        check (defaultEditor->getNumChildComponents() == 1,
               "default editor has a single parameter-list view");
        if (auto* view = dynamic_cast<juce::TreeView*> (defaultEditor->getChildComponent (0)))
        {
            auto* const root = view->getRootItem();
            check (root != nullptr
                          && root->getNumSubItems() == numParams,
                   "default editor lists one entry per parameter");
        }
        else
        {
            check (false, "default editor's child is the parameter TreeView");
        }

        // (task 05b) parameter contract: the old floor/loudness gates are gone, the new
        // cutoff/balance pair is present with the documented defaults, and 16384/32768 are
        // selectable FFT sizes (Auto stays at index 4 so old saved states keep their meaning).
        auto findParam = [&] (const juce::String& id) -> juce::RangedAudioParameter*
        {
            for (auto* p : proc.getParameters())
                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                    if (rp->getParameterID() == id)
                        return rp;
            return nullptr;
        };
        auto* cut = dynamic_cast<juce::AudioParameterFloat*> (findParam ("cutoff"));
        auto* bal = dynamic_cast<juce::AudioParameterFloat*> (findParam ("balance"));
        auto* fft = dynamic_cast<juce::AudioParameterChoice*> (findParam ("fftSize"));
        check (findParam ("floorGate") == nullptr && findParam ("loudnessGate") == nullptr,
               "old floor/loudness gate parameters removed");
        check (cut != nullptr && std::fabs (cut->get() - 0.0f) < 1.0e-6f,
               "cutoff present, default 0 (off / exact no-op)");
        check (bal != nullptr && std::fabs (bal->get() - 0.5f) < 1.0e-6f,
               "balance present, default 0.5");
        // (task 05) spectral comb contract: Sweep 0 % default (off / exact no-op), Notches 1..16
        // default 2, Rate 0..10 Hz default 0 (static; inert while Sweep is 0).
        auto* cmpSweep   = dynamic_cast<juce::AudioParameterFloat*> (findParam ("combSweep"));
        auto* cmpNotches = dynamic_cast<juce::AudioParameterInt*> (findParam ("combNotches"));
        auto* cmpRate    = dynamic_cast<juce::AudioParameterFloat*> (findParam ("combRate"));
        check (cmpSweep != nullptr && std::fabs (cmpSweep->get() - 0.0f) < 1.0e-6f,
               "combSweep present, default 0 (off / exact no-op)");
        check (cmpNotches != nullptr && cmpNotches->get() == 2
                 && std::fabs (cmpNotches->getNormalisableRange().start - 1.0f) < 1.0e-6f
                 && std::fabs (cmpNotches->getNormalisableRange().end - 16.0f) < 1.0e-6f,
               "combNotches present, Int 1..16, default 2");
        check (cmpRate != nullptr && std::fabs (cmpRate->get() - 0.0f) < 1.0e-6f,
               "combRate present, default 0 (static; inert while sweep is 0)");
        if (fft != nullptr)
        {
            check (fft->choices.contains ("16384") && fft->choices.contains ("32768"),
                   "FFT size choices include 16384 and 32768");
            check (fft->choices[4] == "Auto" && fft->getIndex() == 4,
                   "Auto is still the default FFT choice (index 4)");
        }
        else
        {
            check (false, "fftSize is an AudioParameterChoice");
        }
    }

    std::printf (failures == 0 ? "vst3smoke: PASS\n" : "vst3smoke: FAIL\n");
    return failures == 0 ? 0 : 1;
}
