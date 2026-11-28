#include "UiTheme.h"

namespace UiTheme
{
    // §1.1 — the only colour literals allowed in the UI (the audit anchor:
    // every other colour in Source/Ui* must come from these six tokens).
    const juce::Colour bg     (0xff1b1b1e);
    const juce::Colour panel  (0xff242428);
    const juce::Colour line   (0xff3c3c44);
    const juce::Colour text   (0xffe7e7ea);
    const juce::Colour muted  (0xff8b8b94);
    const juce::Colour accent (0xff7bd34f);

    static const juce::String& sansFace()
    {
        return juce::Font::getDefaultSansSerifFontName();
    }

    static juce::Font baseFont (const juce::String& face, float height)
    {
        return juce::Font (juce::FontOptions (height).withName (face));
    }

    void SharpLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&,
                                          int x, int y, int width, int height,
                                          bool isScrollbarVertical,
                                          int thumbStartPosition, int thumbSize,
                                          bool isMouseOver, bool isMouseDown)
    {
        // §1 standing rule on the scrollbar: a flat, radius-0 thumb in the
        // §1.1 palette — `line` at rest, `accent` when live (hover/press),
        // the same state logic as every other widget. The default
        // LookAndFeel_V4 draws a 4px-rounded thumb in an off-palette grey.
        if (thumbSize <= 1)
            return;

        const auto thumb = isScrollbarVertical
                         ? juce::Rectangle<int> (x + 2, thumbStartPosition,
                                                 std::max (2, width - 4), thumbSize)
                         : juce::Rectangle<int> (thumbStartPosition, y + 2,
                                                 thumbSize, std::max (2, height - 4));
        g.setColour (isMouseOver || isMouseDown ? accent : line);
        g.fillRect (thumb);
    }

    juce::Font sectionTitleFont()
    {
        // The spec asks for 600 weight; the default family exposes plain (400)
        // and bold (the 600 step) — bold is the closest available step.
        return baseFont (sansFace(), 13.0f).boldened();
    }

    juce::Font labelFont()   { return baseFont (sansFace(), 11.0f); }
    juce::Font captionFont() { return baseFont (sansFace(), 10.0f); }
    // monoFace() — the JUCE *placeholder* name (<Monospaced>), NOT the
    // fontconfig alias "monospace". JUCE's Linux typeface scan lists only
    // real font-file families, and "monospace" is an alias, not one: a Font
    // with an unresolvable name gets a null native typeface, and JUCE's
    // text shaper then segfaults on the empty glyph run (task 01; see
    // architecture.md §5). The placeholder is mapped to the system's best
    // monospace family per platform — exactly what sansFace() already does
    // for the sans faces.
    static const juce::String& monoFace()
    {
        return juce::Font::getDefaultMonospacedFontName();
    }

    juce::Font readoutFont() { return baseFont (monoFace(), 11.0f); }

    void drawSharpBox (juce::Graphics& g, const juce::Rectangle<int>& r, juce::Colour fill, juce::Colour border)
    {
        // The whole of the style: flat solid fill, 1px border, radius 0.
        g.setColour (fill);
        g.fillRect (r);
        g.setColour (border);
        g.drawRect (r, 1);
    }

    void drawText (juce::Graphics& g, const juce::String& s, const juce::Rectangle<float>& r, const juce::Font& f, juce::Colour c)
    {
        g.setFont (f);
        g.setColour (c);
        g.drawText (s, r.toNearestInt(), juce::Justification::centred, true);
    }

    void drawSectionTitle (juce::Graphics& g, const juce::Rectangle<float>& r, const juce::String& raw)
    {
        // §1.2: 600 weight, 13px, UPPERCASE, +1px letter spacing, colour text.
        const auto font = sectionTitleFont();
        g.setFont (font);
        g.setColour (text);
        const auto s = raw.toUpperCase();
        const auto rect = r.toNearestInt();
        float x = (float) rect.getX();
        const int len = s.length();
        for (int i = 0; i < len; ++i)
        {
            const auto one = s.substring (i, i + 1);
            const int w = std::max (1, juce::GlyphArrangement::getStringWidthInt (font, one));
            g.drawText (one, (int) x, rect.getY(), w, rect.getHeight(),
                        juce::Justification::centredLeft, false);
            x += (float) w + 1.0f;   // the +1px letter spacing
        }
    }
}
