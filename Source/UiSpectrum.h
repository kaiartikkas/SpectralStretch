#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "UiTheme.h"
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// The SPECTRUM hero display — tasks/17-spectrograph.md (spec §3).
//
// A real-time view of the analysis spectrum: the peak partials (the sine
// bank being synthesized) plus the residual/noise band, drawn from the
// engine's per-hop state via the read-only SpectrumView snapshot
// (SpectralEngine.h) — the Harmor "visual feedback" borrow (spec §6).
//
// Threading (spec §3 refresh): a juce::Timer at 30 fps on the message
// thread calls processor.getEngineSpectrumView() (which takes engineLock
// and copies state) into the stored `view` member and repaints.
// paint() reads ONLY the stored view — lock-free, never touches the
// engine. The audio thread is never touched by anything in this file.
//
// Style: UiTheme tokens only, flat fills, 1px line borders, radius 0
// (the §1 standing rule, grep-audited).
class UiSpectrum : public juce::Component,
                   private juce::Timer
{
public:
    explicit UiSpectrum (SpectralStretchAudioProcessor& p);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void timerCallback() override;

    // Frequency -> x, in the plot rectangle (log-Hz default; linear bonus).
    float freqToX (float hz, const juce::Rectangle<float>& plot) const;

    // The top-left axis tab (the spec §3 bonus toggle, spec §6 Harmor
    // "Oct / Hz" switch): LOG is the default, HZ the bonus.
    static juce::Rectangle<int> axisTabRect()   { return { 8, 4, 36, 16 }; }

    SpectralStretchAudioProcessor& proc;
    ss::SpectrumView view;             // the last snapshot (message thread only)
    bool linearAxis = false;           // false = log-Hz (the required default)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrum)
};
