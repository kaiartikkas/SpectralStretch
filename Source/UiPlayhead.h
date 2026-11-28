#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "UiTheme.h"
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// The PLAYHEAD / buffer display — tasks/18-playhead-buffer-visual.md (spec §4).
//
// Two things the user can't see today (R7): (a) where the analysis
// PLAYHEAD sits relative to the incoming audio, and (b) what the audio
// BUFFER contains — the raw input history the engine is re-synthesizing.
// At non-1.0 speeds the playhead moves faster/slower than the write head,
// so the gap between them is the buffer/delay this strip visualizes.
//
// Data source (spec §4, grounded): the task-18 extension of the read-only
// SpectrumView snapshot (SpectralEngine.h) — writeCount, readPos,
// effSpeed, lagMax, and the last H samples of chan[0].buf (copied by the
// engine's const copyRange), all via
// processor.getEngineSpectrumView().
//
// Threading (spec §4 refresh): a juce::Timer at 30 fps on the message
// thread (the task-17 pattern; each display runs its own timer) calls
// processor.getEngineSpectrumView() (which takes engineLock and copies
// state) into the stored `view` member and repaints. paint() reads ONLY
// the stored view — lock-free, never touches the engine. The audio thread
// is never touched by anything in this file.
//
// Style: UiTheme tokens only, flat fills, 1px line borders, radius 0
// (the §1 standing rule, grep-audited).
class UiPlayhead : public juce::Component,
                   private juce::Timer
{
public:
    explicit UiPlayhead (SpectralStretchAudioProcessor& p);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void timerCallback() override;

    // §4 x-mapping: sample index i -> x in the strip rectangle —
    // x = right - (writeCount - i) / (W*fs) * width, clamped to the window.
    // Every marker (waveform, write head, playhead, window, latency)
    // shares this one mapping.
    float sampleToX (double i, const juce::Rectangle<float>& strip) const;

    // The top-left window tab: cycles the displayed window W through
    // 0.5/1/2/4/8 s (§4 allows 0.5-8 s, default 2.0 s).
    static juce::Rectangle<int> windowTabRect()   { return { 8, 4, 40, 16 }; }

    SpectralStretchAudioProcessor& proc;
    ss::SpectrumView view;             // the last snapshot (message thread only)
    double windowSeconds = 2.0;        // §4 default display window (0.5-8 s allowed)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiPlayhead)
};
