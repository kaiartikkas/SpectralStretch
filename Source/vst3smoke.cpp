/*
  vst3smoke — host-side VST3 smoke test (task 20).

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

    std::printf (failures == 0 ? "vst3smoke: PASS\n" : "vst3smoke: FAIL\n");
    return failures == 0 ? 0 : 1;
}
