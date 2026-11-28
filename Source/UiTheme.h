#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// UiTheme — the standing UI theme (tasks/12-ui-overview.md §1; task 13).
//
// The one rule: sharp, flat, minimal. Every drawn primitive is a rectangle
// with radius 0 and a 1px UiTheme::line border, flat solid fills only.
// The conformance audit (tasks/13-theme-foundation.md #3) greps Source/Ui*
// for rounded/shadowed/gradient keywords and for colour literals outside
// the six §1.1 tokens below, and must find nothing.
namespace UiTheme
{
    // §1.1 palette — the only six colours the UI may use. Defined once in
    // UiTheme.cpp (extern here: a namespace-scope const without an
    // initializer is already a definition in C++, so the header must not
    // repeat the definition).
    extern const juce::Colour bg;      // #1B1B1E  editor background
    extern const juce::Colour panel;   // #242428  section / row fill
    extern const juce::Colour line;    // #3C3C44  borders, separators, ticks (exactly 1px)
    extern const juce::Colour text;    // #E7E7EA  labels, values
    extern const juce::Colour muted;   // #8B8B94  captions, units, off-state
    extern const juce::Colour accent;  // #7BD34F  the single accent: live / on / value

    // §1.2 typography — one family (JUCE default sans), weights 400/600 only.
    juce::Font sectionTitleFont();   // 600 weight, 13px (drawn uppercase, +1px spacing)
    juce::Font labelFont();          // 400 weight, 11px
    juce::Font captionFont();        // 400 weight, 10px
    juce::Font readoutFont();        // 11px monospace (tabular numerals)

    // §1.3 spacing — 4px base grid; every gap is a multiple of 4.
    constexpr int s1 = 4;    // intra-control padding
    constexpr int s2 = 8;    // gap between controls in a row
    constexpr int s3 = 12;   // section inner padding; gap between sections
    constexpr int s4 = 16;   // editor outer margin
    constexpr int rowHeight = 32;       // control row
    constexpr int titleRowHeight = 20;  // section title row

    // Shared drawing helpers — every widget draws through these, so the
    // radius-0 / 1px-border rule lives in one place.
    void drawSharpBox (juce::Graphics&, const juce::Rectangle<int>&, juce::Colour fill, juce::Colour border);
    void drawText (juce::Graphics&, const juce::String&, const juce::Rectangle<float>&, const juce::Font&, juce::Colour);
    void drawSectionTitle (juce::Graphics&, const juce::Rectangle<float>&, const juce::String&);
}
