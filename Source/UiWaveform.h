#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <vector>
#include "UiHistory.h"

class SpectralStretchAudioProcessor;

// UiWaveform — whole-buffer input history + playhead + A/B wet overlay +
// 1 ms Follow (task 22).
//
// Modes:
//   * whole buffer (default): the used input history (up to the engine's 30 s
//     horizon) maps to the full plot width. While the history is shorter than
//     the horizon this shows as much as exists and displays a faint ASCII
//     `WARMING UP` caption in the header (never over the trace).
//   * Follow (`followPlayhead`): one fixed 1 ms window centred on the engine
//     analysis playhead; the playhead stays centred and the waveform scrolls.
//     The window is clamped at the buffer edges while the history is short.
//
// Input is A; the wet output is B (`showWet`). Both are drawn in the same
// window with an alpha composite so the colours mix where they overlap; at
// speed 1 they align, at speed != 1 they show the stretch.
//
// Data comes from SpectralStretchAudioProcessor::getWaveformSnapshot() (the
// lock-free UI history ring; the engine is only read for the playhead). The
// 20 Hz timer only repaints; paint() refreshes the snapshot, so the headless
// GUI tests see the current state after driving processBlock().
class UiWaveform : public juce::Component,
                   private juce::Timer
{
public:
    explicit UiWaveform (SpectralStretchAudioProcessor& p);
    ~UiWaveform() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // ---- clean read-only state for the GUI tests --------------------------
    bool getFollowState() const noexcept        { return followPlayhead; }
    bool getWetOverlayState() const noexcept    { return showWet; }
    bool isWarmingUp() const noexcept           { return warming; }
    int getPlayheadX() const noexcept           { return playheadX; }
    int getFollowWindowSamples() const noexcept { return followSamples; }
    int64_t getUsedSamples() const noexcept     { return usedSamples; }
    int64_t getCapacitySamples() const noexcept { return capacitySamples; }
    juce::Rectangle<int> getPlotBounds() const noexcept { return plotBounds; }
    juce::Rectangle<int> getWarmingLabelBounds() const noexcept { return warmingLabelBounds; }
    float getWarmingLabelAlpha() const noexcept { return warmingAlpha; }

    // Plot-column queries (x is 0..plotWidth-1) for the A/B overlay gate.
    bool columnHasA (int x) const noexcept;
    bool columnHasB (int x) const noexcept;
    juce::Colour columnAColour (int x) const noexcept;
    juce::Colour columnBColour (int x) const noexcept;
    juce::Colour columnBlendColour (int x) const noexcept;

    static juce::Colour inputColour();
    static juce::Colour wetColour();

private:
    void timerCallback() override;

    void refresh();
    juce::Rectangle<int> calculatePlotBounds() const;
    void computeColumns();
    void drawEnvelopes (juce::Graphics&) const;
    void drawTextRows (juce::Graphics&);

    struct Envelope { bool has = false; float lo = 0.0f, hi = 0.0f; };

    Envelope queryDecimated (int64_t p0, int64_t p1, bool wet) const;
    Envelope queryHiRes (int64_t p0, int64_t p1, bool wet) const;
    void storeColumn (int px, const Envelope& a, const Envelope& b);

    SpectralStretchAudioProcessor& proc;

    juce::TextButton followButton;
    juce::TextButton wetButton;

    ss::WaveSnapshot snap;
    bool followPlayhead = false;
    bool showWet = false;
    bool warming = false;

    int followSamples = 48;
    int playheadX = 0;
    int64_t usedSamples = 0;
    int64_t capacitySamples = 0;

    juce::Rectangle<int> plotBounds;
    juce::Rectangle<int> warmingLabelBounds;
    float warmingAlpha = 0.35f;

    // Per plot column, from the last compute.
    std::vector<uint8_t> columnA, columnB;
    std::vector<float> aLo, aHi, bLo, bHi;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiWaveform)
};
