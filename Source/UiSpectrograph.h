#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <deque>
#include "SpectralEngine.h"

class SpectralStretchAudioProcessor;

// UiSpectrograph — the narrow right-strip colour spectrogram (task 22,
// reworked by tasks 24 and 28).
//
// Scrolling spectrogram: log-frequency vertical axis, time horizontal,
// colour = partial level in dB against a fixed full-scale reference
// (black at the -90 dB floor, magenta at mid level, white at 0 dB).
//
// task 28 changes:
//   * the trail keeps its PER-COLUMN display data (frequency + level of every
//     partial at that tick), so a display-parameter change re-renders the
//     existing history instead of refilling it from the newest frame;
//   * resizes are crisp: a width change copies columns 1:1 at nearest quality
//     and a height change re-renders the stored columns at the new row scale
//     (no bilinear blur);
//   * scroll speed (1x-4x, default 2x = two columns per 20 Hz tick) shortens
//     the visible history span; it is display-only;
//   * a display-only frequency bias (+/-24 st) moves the content AND the
//     log-frequency markers; the gain tilt moves neither (only brightness);
//   * band thickness follows an absolute bandwidth, so low partials are
//     fatter than high ones on the log axis;
//   * successive ticks are connected with a vertical segment, so a vibrato is
//     a continuous trace, not separated dots.
//
// task 32 (trace continuity, Harmor-style):
//   * every column is joined to its neighbours by a REAL antialiased line
//     between the matched partial rows (nearest log-frequency, up to 4
//     octaves), not by a 0.5-octave-gated vertical segment at one column;
//   * the trace follows the engine's interpolation mode: Linear = straight
//     chord, Cubic = Catmull-Rom through the neighbour points, Off (stepped)
//     = hold-only, no diagonal connector;
//   * a partial is a thin 1-2 px full-level core plus a soft low-alpha glow
//     that keeps the absolute-bandwidth low-end thickness, instead of a solid
//     fat block.
//
// task 38 (trace fidelity + speed modes):
//   * every partial is drawn as a float-coordinate antialiased juce::Path
//     (sub-pixel rows, ~2 px core + soft glow), so a static tone is a flat
//     sub-pixel line and a vibrato is a smooth curve instead of integer row
//     stamps;
//   * the connector uses the engine's read-only partial identity
//     (channel, bank slot, birth generation) instead of nearest frequency:
//     a birth starts a line, a death ends it and no connector crosses a
//     slot reuse, so a start/stop is never drawn as a vertical bar;
//   * scroll speed is exactly 0.25x / 2x / 10x (default 2x) with a
//     fractional columns/second accumulator (20 * speed columns/s), so
//     0.25x pushes one column every four 20 Hz ticks and 10x ten per tick.
//
// task 33 (low-frequency support):
//   * the log-frequency axis floor is 5 Hz (was 20 Hz), so a tracked 10 Hz
//     tone is a steady trace a little above the bottom instead of being
//     clamped to a 20 Hz edge; the 100 Hz / 1 kHz / 10 kHz markers still
//     use the same mapping. Display only: the engine's dedicated sub-cut
//     path supplies the low partial (LowBand.cpp).
//
// task 35 (60 Hz display tick, unchanged scroll time):
//   * no per-component timer; the editor's single 60 Hz timer calls
//     `onDisplayDataTick()` at 20 Hz (one engine view + column push per data
//     tick) and repaints the cached trail at 60 Hz.
//   * the scroll accumulator is fed in COLUMNS PER SECOND (20 * speed) times
//     the elapsed data-tick seconds, so 0.25x / 2x / 10x keep exactly the same
//     visible time span after the timer change.
//
// Test seams (read-only display state; no audio involvement):
//   `advanceTrail()` is the 20 Hz data tick — the headless tests call it to
//   build a time history; `getTrailImage()`/`getTrailWidth()` expose the trail,
//   `rowForHz()`/`rowForHzFloat()` and `getLastDrawnRow()` the drawn mapping;
//   `getMarkerRow()` the log-frequency marker positions; `getDisplayTilt/Bias/
//   ScrollSpeed()` and `getSpeedMode()` the display-only controls;
//   `getTraceInterpolation()` the mode the trace was last drawn with;
//   `pushTestColumn()` / `pushIdentifiedColumn()` build synthetic histories.
//
// The controls are DISPLAY-ONLY and never write an audio parameter.
class UiSpectrograph : public juce::Component
{
public:
    explicit UiSpectrograph (SpectralStretchAudioProcessor& p);
    ~UiSpectrograph() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // (task 35) The editor's 60 Hz timer calls exactly this at 20 Hz: one
    // engine view read + scroll/push. The 60 Hz paints between data ticks draw
    // the cached trail.
    void onDisplayDataTick();

    // Display-only controls (never write an audio parameter).
    float getDisplayTilt() const noexcept { return displayTilt; }      // dB/oct
    float getDisplayBias() const noexcept { return displayBias; }      // semitones
    // (task 38) The scroll factor in use: exactly 0.25, 2 or 10.
    double getScrollSpeed() const noexcept;
    int   getSpeedMode() const noexcept { return speedMode; }          // 0 / 1 / 2
    static constexpr int kSpeedModeCount = 3;
    // (task 32) The interpolation mode the trail was last drawn with:
    // 0 = Linear, 1 = Cubic, 2 = Off (stepped). Read from the APVTS choice.
    int   getTraceInterpolation() const noexcept { return traceInterp; }
    juce::Rectangle<int> getPlotBounds() const noexcept { return plotBounds; }

    // (task 24) One trail data tick: pull the current engine view and push a
    // column. `onDisplayDataTick()` calls this from the editor's 20 Hz data
    // phase; the headless tests call it directly.
    void advanceTrail();

    // (task 32) Display-only test seam: push one synthetic trail tick from
    // (Hz, linear amplitude) pairs. It builds the on-screen history exactly
    // like a real tick and never touches the engine or an audio parameter;
    // `gui_tests` uses it to gate the trace shape without engine leakage.
    void pushTestColumn (const std::vector<std::pair<float, float>>& lines);

    // (task 38) Same, with an explicit per-line identity: columns with the same
    // `id` are the same partial; a changed/absent id starts/ends a line. Used
    // by the birth/death gate.
    struct TestTraceLine { float hz = 0.0f; float amp = 0.0f; int id = 0; };
    void pushIdentifiedColumn (const std::vector<TestTraceLine>& lines);

    // (task 38) Display-only test seam: drop the stored history and start from
    // an empty trail (used before a new stress run; never touches the engine).
    void clearTrail();

    // (task 24/28) Trail state for the hard gates.
    static constexpr int kTrailMax = 2208;   // 57.5 % of a 3840-wide window
    static constexpr double kDataTickHz = 20.0;
    int getTrailWidth() const noexcept  { return trailW; }
    int getTrailHeight() const noexcept { return trailH; }
    // Visible history span in seconds: trailW columns at 20 * speed columns/s.
    double getTrailSeconds() const noexcept
    {
        return (double) trailW / (kDataTickHz * getScrollSpeed());
    }
    // (task 38) Fractional scroll accumulator and the number of columns pushed
    // so far (read-only test seams for the 0.25x / 2x / 10x gate).
    double getColumnCarry() const noexcept { return columnCarry; }
    long long getPushedColumnCount() const noexcept { return pushedColumns; }
    juce::Image& getTrailImage() noexcept { return trail; }

    // Log-frequency row mapping actually used to draw (trail coordinates,
    // 0 = top). Applies the display frequency bias (the markers use it too).
    int rowForHz (double hz) const;
    // (task 38) The same mapping with sub-pixel rows (the trace's coordinate).
    float rowForHzFloat (double hz) const;

    // Marker rows for 100 Hz / 1 kHz / 10 kHz in PLOT coordinates (0 = top of
    // the plot); -1 when the marker is outside the displayed axis. These move
    // with the frequency bias and stay put under the gain tilt.
    int getMarkerRow (int index) const;   // 0 = 100 Hz, 1 = 1 kHz, 2 = 10 kHz

    int getLastDrawnRow (int channel, int partial) const;
    float getLastDrawnHz (int channel, int partial) const;
    int getLastPartialCount (int channel) const;

private:
    // One partial as displayed at one tick: PRE-tilt linear amplitude and the
    // true (measured/rendered) frequency. The display gain and the frequency
    // axis are applied when the column is rendered from this data.
    struct DisplayLine
    {
        float hz = 0.0f;
        float amp = 0.0f;
        // (task 38) Read-only identity. Synthetic test lines use a channel
        // outside 0/1 and their `id` as the slot, so they never collide with
        // real engine lines.
        int channel = 0;
        int slot = -1;
        uint32_t birth = 0;
    };
    struct IdEntry
    {
        uint64_t key = 0;
        int index = 0;
    };
    struct DisplayColumn
    {
        std::vector<DisplayLine> lines;   // sorted ascending by hz
        std::vector<IdEntry> byId;        // sorted by identity key (task 38)
    };

    juce::Rectangle<int> calculatePlotBounds() const;
    void ensureTrail();
    DisplayColumn makeColumn (const ss::SpectrumView& view) const;
    void buildColumnIndex (DisplayColumn& column) const;
    // Draw one display column: its antialiased float-coordinate core + glow,
    // plus the interpolated connector half-segments towards the previous and
    // the next column (task 32/38). A connector is drawn only when the same
    // partial identity is present in the neighbour; a null `next` is the live
    // head (no outgoing half yet).
    void drawColumn (juce::Graphics&, int x, int width, int height,
                     const DisplayColumn& column,
                     const DisplayColumn* previous,
                     const DisplayColumn* next,
                     const DisplayColumn* previous2,
                     const DisplayColumn* next2);
    // Redraw a run of stored columns from their data (the tail after a tick,
    // or the whole history after a display change). Every column is drawn the
    // same way, so a live tail and a later re-render are identical.
    void drawHistoryRange (juce::Graphics&, int fromX, int count, int height);
    void syncTraceInterpolation();
    void fillTrail (const ss::SpectrumView& view);
    void scrollAndPush (const ss::SpectrumView& view);
    void pushColumn (const DisplayColumn& column, int steps);
    int  pendingColumns (double seconds);   // consume columns/s accumulator (task 38/35)
    void rerenderHistory();
    float bandHalfWidthRows (double hz, int height) const;
    void updateTiltLabel();
    void updateBiasLabel();
    void updateSpeedLabel();
    void nudgeTilt (float delta);
    void nudgeBias (float delta);
    void nudgeSpeed (int delta);

    SpectralStretchAudioProcessor& proc;

    juce::TextButton tiltDown, tiltUp;
    juce::Label tiltLabel;
    juce::TextButton biasDown, biasUp;
    juce::Label biasLabel;
    juce::TextButton speedDown, speedUp;
    juce::Label speedLabel;

    juce::Image trail;
    int trailW = 0, trailH = 0;
    bool trailValid = false;
    bool trailDirty = false;          // re-render the stored history on next paint
    bool syntheticHead = false;       // head came from pushTestColumn (test seam)
    ss::SpectrumView lastView;

    // One entry per displayed column, oldest first; size == trailW.
    std::deque<DisplayColumn> history;

    // (task 24) What the last drawn column used (for the display gates).
    std::vector<std::vector<int>> lastRow;
    std::vector<std::vector<float>> lastHz;

    float displayTilt = 0.0f;         // dB/oct, display gain
    float displayBias = 0.0f;         // semitones, display frequency offset
    int   speedMode = 1;              // (task 38) 0 = 0.25x, 1 = 2x, 2 = 10x
    double columnCarry = 0.0;         // fractional columns pending
    long long pushedColumns = 0;      // total columns pushed (test seam)
    int   traceInterp = 1;            // 0 Linear / 1 Cubic / 2 Off (task 32)
    juce::Rectangle<int> plotBounds;
    int markerRows[3] = { -1, -1, -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSpectrograph)
};
