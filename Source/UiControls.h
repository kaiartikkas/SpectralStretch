#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include "UiTheme.h"

// Sharp control primitives — tasks/12-ui-overview.md §1.4 (task 13, foundation).
//
// Every widget: radius-0 rectangles, 1px UiTheme::line border, flat solid
// fills, colours only from the six UiTheme tokens. States per §1.4: hover =
// accent border (fill unchanged); pressed/selected = accent fill with bg
// text. No animation, no radius, no shadow.
//
// The parameter-bound widgets (UiSquareKnob, UiMeter, UiSwitch, UiSegmented,
// UiStepper) take (AudioProcessorValueTreeState&, parameter id), read and
// write the parameter through the APVTS, and repaint when it changes, so
// task 14 can drop them into UiSectionPanel rows with one call.
// UiSectionPanel is the unbound container (title row + bordered body + rows).
namespace UiControls
{
    //==========================================================================
    /** Base for the parameter-bound widgets: value get/set + repaint on change. */
    class UiBound : public juce::Component,
                    private juce::AudioProcessorValueTreeState::Listener
    {
    public:
        UiBound (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId);
        ~UiBound() override;

        float getValue() const;                                   // normalised 0..1
        void setValue (float normalisedValue);                    // notifies the host
        float getDefaultValue() const;                            // normalised
        juce::String getText() const;                             // current value as text
        juce::RangedAudioParameter* getParameter() const { return param; }
        juce::AudioProcessorValueTreeState* getApvts() const { return apvts; }

    protected:
        void parameterChanged (const juce::String& parameterID, float newValue) override;

    private:
        juce::AudioProcessorValueTreeState* apvts = nullptr;
        juce::RangedAudioParameter* param = nullptr;
        juce::String paramId;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiBound)
    };

    //==========================================================================
    /** Square rotary — §1.4: square track (1px line border), a square accent
        handle with a 1px bg outline that rotates between two corner detents
        (no full turn, no arc), one accent tick from centre to the handle, a
        1px centre notch when bipolar, numeric readout below (accent when
        non-default, muted at the default). Vertical drag; double-click
        resets to the default; right-click types the value. */
    class UiSquareKnob : public UiBound
    {
    public:
        UiSquareKnob (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
            : UiBound (a, parameterId) {}

        void setBipolar (bool isBipolar) { bipolar = isBipolar; repaint(); }
        bool isBipolar() const { return bipolar; }

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

    private:
        void typeValueIn();

        bool bipolar = false;
        bool hovered = false;
        bool dragging = false;
        float dragStartValue = 0.0f;
        int dragStartY = 0;
    };

    //==========================================================================
    /** Rectangular meter — §1.4: vertical bar (1px line border, panel fill),
        accent fill from the bottom up to the value, 1px line grid at
        25/50/75 %, value readout beside it. Bound to the 0..1 level.
        Vertical drag sets the level (200 px = full range, up increases);
        double-click resets to the default (task 15: the level half of an
        on/off+level pair must be settable, not just read). */
    class UiMeter : public UiBound
    {
    public:
        UiMeter (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
            : UiBound (a, parameterId) {}

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        bool dragging = false;
        float dragStartValue = 0.0f;
        int dragStartY = 0;
    };

    //==========================================================================
    /** On/off switch — §1.4: 1px line bordered rectangle, a bg square that
        slides left (off) / right (on); accent fill when on, muted when off.
        Click toggles the bound parameter. "On" means the bound value is
        greater than 0 (task 15: the on/off half of an on/off+level pair,
        where a non-zero level means "live"); identical for a 0/1 bool. */
    class UiSwitch : public UiBound
    {
    public:
        UiSwitch (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
            : UiBound (a, parameterId) {}

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

    private:
        bool hovered = false;
    };

    //==========================================================================
    /** Segmented control — §1.4: 1px line bordered row of equal cells with
        1px line dividers; the selected cell is accent-filled with bg text,
        the others panel-filled with text. When a cell label doesn't fit the
        width, a themed juce::ComboBox takes over (still radius-0, still the
        six tokens) — the swap the spec explicitly allows. */
    class UiSegmented : public UiBound
    {
    public:
        explicit UiSegmented (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

    protected:
        void parameterChanged (const juce::String&, float) override;

    private:
        juce::StringArray choices;
        juce::ComboBox fallback;
        bool useFallback = false;
        int hoverCell = -1;
    };

    //==========================================================================
    /** Stepper — §1.4: [ - ] [ value ] [ + ], three sharp rectangles; - and +
        are 1px line bordered buttons, the value is an editable text field
        with tabular numerals. Step 1 in the parameter's own units; long-press
        repeats; clicking the value starts editing (Enter commits, Escape
        reverts). */
    class UiStepper : public UiBound,
                      private juce::Timer
    {
    public:
        explicit UiStepper (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

    protected:
        void parameterChanged (const juce::String&, float) override;
        void timerCallback() override;

    private:
        void step (int direction);
        void commitText();

        juce::TextEditor field;
        juce::Rectangle<int> minusRect, plusRect, valueRect;
        bool hoverMinus = false, hoverPlus = false;
        bool pressMinus = false, pressPlus = false;
        int repeatDirection = 0;
    };

    //==========================================================================
    /** Section panel — §1.3/§2: a 20px title row (uppercase, +1px spacing)
        above a 1px line bordered, panel-filled body with s3 padding; rows
        are stacked top to bottom at 32px, s2 apart. Rows are DISPLAYED by
        the panel but owned by the caller (the editor): this JUCE 8.0.4
        checkout's OwnedArray::add has no non-owning overload, so the panel
        tracks rows in a plain pointer array and never deletes them (task 15
        fix — an editor member row added to an owning array would otherwise
        be double-deleted on shutdown). */
    class UiSectionPanel : public juce::Component
    {
    public:
        explicit UiSectionPanel (const juce::String& sectionTitle)
            : title (sectionTitle) {}

        int addRow (juce::Component& row);          // returns the row index (non-owning)
        juce::Component* getRow (int index) const   { return rows[index]; }
        int getNumRows() const                      { return rows.size(); }
        const juce::String& getTitle() const        { return title; }

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        juce::String title;
        juce::Array<juce::Component*> rows;         // non-owning: the caller owns the rows
    };
}
