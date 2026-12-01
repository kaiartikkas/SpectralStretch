#include "UiEditor.h"

#include <array>

namespace
{
    constexpr int kNameDefault = 11, kNameMin = 9;
    constexpr int kValueDefault = 11, kValueMin = 9;
    constexpr int kHeaderDefault = 12, kHeaderMin = 10;
    constexpr int kComboDefault = 22, kComboMin = 16;

    constexpr int kPad          = 8;
    constexpr int kGap          = 6;
    constexpr int kCardPadH     = 0;
    constexpr int kCardPadV     = 0;
    constexpr int kToggleHeight = 22;
    constexpr int kComboMax     = 24;

    // (task 54) The dial zone is no longer a fixed pixel rectangle derived from
    // the 800x450 baseline. It takes the space the window gives it: its width
    // follows the content (the four card columns) and the height fills the
    // region below the waveform. The waveform and spectrograph keep sensible
    // minima so both displays stay usable at the minimum window size.
    constexpr int kHeaderH      = 24;
    constexpr int kSpecMinW     = 104;   // spectrograph minimum at 800x450 (13 %; task 59/R26)
    constexpr int kWaveMinH     = 90;    // 20 % of 450
    // (task 54, restored by task 59) The waveform keeps its 64 px absolute minimum at 800x450;
    // the task-59 dial made the MOTION card wider instead, so the extra room comes from the
    // spectrograph minimum (R26), not from the waveform.
    constexpr int kWaveAbsMinH  = 64;

    // (task 21 refinement, task 31 three tiers, task 54) Standard tier
    // diameters 96 / 62 / 48 (small = hero / 2 exactly). They are the minimum
    // visual size, not a fixed-zone constraint: all three are >= 48 px and the
    // dials never shrink below the small tier.
    constexpr int kHeroKnob  = 96;
    constexpr int kLargeKnob = 62;
    constexpr int kSmallKnob = 48;

    int lerpSize (int lo, int hi, float t)
    {
        return juce::roundToInt ((float) lo + ((float) hi - (float) lo) * t);
    }

    int textWidth (const juce::Font& font, const juce::String& text)
    {
        // Font::getStringWidth is deprecated in JUCE 8 in favour of the text
        // layout classes. Replacing it with GlyphArrangement would change this
        // display-only fit metric (and therefore the compact card cells), and
        // this cleanup task must not change the layout, so keep the simple
        // metric. The deprecation is scoped to this one call on every compiler
        // that warns about it (GCC/Clang -Wdeprecated-declarations, MSVC
        // C4996), like the -Wfloat-equal guards.
#if defined (__GNUC__)
   #pragma GCC diagnostic push
   #pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined (_MSC_VER)
   #pragma warning (push)
   #pragma warning (disable: 4996)
#endif
        return juce::roundToInt (font.getStringWidth (text));
#if defined (__GNUC__)
   #pragma GCC diagnostic pop
#elif defined (_MSC_VER)
   #pragma warning (pop)
#endif
    }

    // (task 21) The nine visible functional groups, in column order:
    // columns 0..3 are packed left -> right. Each inner vector is one control
    // column inside the card; each cell in it is stacked vertically.
    struct GroupDef
    {
        const char* id;
        const char* title;
        std::vector<std::vector<const char*>> columns;
    };

    // (task 31, relaxed by task 54) The four logical card columns keep their
    // current grouping and relative order. Their physical width now follows the
    // available dial-zone width; the cards stay content-sized and are stacked
    // vertically inside each column.
    const std::array<GroupDef, 9> kGroupDefs {{
        // (task 51, task 59) Speed and Pitch keep a column each; the Pitch Grid dial (task 59)
        // and Hold share the third column. This keeps the card 142 px tall (the task-51 combo
        // layout was shorter, but the dial is a real 48 px knob): the card is wider, and R26
        // gives the spectrograph 104 px at the absolute 800x450 minimum instead of 120.
        { "group_motion", "MOTION",
          { { "speed" }, { "pitch" }, { "pitchQuant", "timeQuant" } } },
        // (task 46) Hop joins the Bank/FFT combo column.
        { "group_engine", "ENGINE",
          { { "bankSize", "fftSize", "hopSize" }, { "interpolationMode", "seed" } } },
        { "group_comb", "COMB",
          { { "combSweep" }, { "combNotches" }, { "combRate" } } },

        { "group_tonal", "TONAL",
          { { "refractor", "formantSemis" }, { "release", "pluckAmount", "pluckCurve" } } },
        { "group_clone", "CLONE",
          { { "cloneAmount" }, { "cloneShift" }, { "cloneSpread" } } },

        { "group_blur", "BLUR",
          { { "blurAmount", "blurWidth" }, { "blurTension" } } },
        { "group_output", "OUTPUT",
          { { "enabled", "mix" }, { "gain", "freeRunning" } } },

        { "group_spectral", "SPECTRAL",
          { { "cutoff", "balance" }, { "spectralTilt", "sineLimiterThreshold" } } },
        { "group_texture", "TEXTURE",
          { { "residual" }, { "phaseDecorrelation" } } },
    }};

    // Column 0: motion/engine/comb, column 1: tonal/clone, column 2:
    // blur/output, column 3: spectral/texture.
    constexpr int kColumnStart[] = { 0, 3, 5, 7, 9 };

    bool isHeroGroup (const juce::String& id)
    {
        return id == "group_motion" || id == "group_tonal"
            || id == "group_blur" || id == "group_spectral";
    }
}

int SpectralStretchEditor::knobSizeFor (Tier tier) const
{
    // (task 54) Standard tier diameters, independent of the window size. They
    // are the minimum sizes (small = 48 px, >= the hard 48 px floor).
    switch (tier)
    {
        case Tier::hero:   return kHeroKnob;
        case Tier::large:  return kLargeKnob;
        case Tier::small:  return kSmallKnob;
    }
    return kSmallKnob;
}

int SpectralStretchEditor::nameHeight() const
{
    return lerpSize (kNameMin, kNameDefault, knobScale);
}

int SpectralStretchEditor::valueHeight() const
{
    return lerpSize (kValueMin, kValueDefault, knobScale);
}

int SpectralStretchEditor::headerHeight() const
{
    return lerpSize (kHeaderMin, kHeaderDefault, knobScale);
}

int SpectralStretchEditor::comboTallHeight() const
{
    return lerpSize (kComboMin, kComboDefault, knobScale);
}

void SpectralStretchEditor::buildLayout()
{
    for (const auto& def : kGroupDefs)
    {
        auto* card = groupCards.add (new UiGroupCard (def.id, def.title));
        card->setHeroGroup (isHeroGroup (def.id));
        dialZone.addAndMakeVisible (*card);

        Group group;
        group.card = card;
        for (const auto& column : def.columns)
        {
            CellColumn cells;
            for (const char* id : column)
                cells.push_back (buildControl (id, *card));
            group.columns.push_back (std::move (cells));
        }
        // (task 59) Keep the ordered cell list so resized() can reflow MOTION between its
        // 2-column (normal) and 3-column (800x450 minimum) arrangements without rebuilding
        // any component or attachment.
        for (const auto& column : group.columns)
            for (const auto& cell : column)
                group.flatCells.push_back (cell);
        groups.push_back (std::move (group));
    }
}

void SpectralStretchEditor::layoutCell (Cell& cell, juce::Rectangle<int> r)
{
    const int nameH  = nameHeight();
    const int valueH = valueHeight();

    if (auto* slider = dynamic_cast<juce::Slider*> (cell.control))
    {
        const int knob = knobSizeFor (cell.tier);
        const int contentH = nameH + knob + valueH;
        const int y = r.getY() + juce::jmax (0, (r.getHeight() - contentH) / 2);

        if (cell.name != nullptr)
            cell.name->setBounds (r.getX() + 1, y, juce::jmax (1, r.getWidth() - 2), nameH);

        slider->setBounds (r.getCentreX() - knob / 2, y + nameH, knob, knob);

        if (cell.value != nullptr)
            cell.value->setBounds (r.getX() + 1, y + nameH + knob,
                                   juce::jmax (1, r.getWidth() - 2), valueH);
    }
    else if (auto* toggle = dynamic_cast<juce::ToggleButton*> (cell.control))
    {
        toggle->setBounds (r.getX() + 2, r.getCentreY() - kToggleHeight / 2,
                           juce::jmax (20, r.getWidth() - 4), kToggleHeight);
    }
    else if (cell.control != nullptr)
    {
        const int controlWidth = juce::jmax (20, r.getWidth() - 8);
        const int comboHeight = juce::jlimit (16, kComboMax,
                                              r.getHeight() - nameH - 2);
        const int contentH = nameH + comboHeight;
        const int y = r.getY() + juce::jmax (0, (r.getHeight() - contentH) / 2);

        if (cell.name != nullptr)
            cell.name->setBounds (r.getX() + 1, y, juce::jmax (1, r.getWidth() - 2), nameH);

        cell.control->setBounds (r.getCentreX() - controlWidth / 2,
                                 y + nameH, controlWidth, comboHeight);
    }
}

int SpectralStretchEditor::cellHeightFor (const Cell& cell) const
{
    if (dynamic_cast<juce::ToggleButton*> (cell.control) != nullptr)
        return kToggleHeight;

    if (dynamic_cast<juce::Slider*> (cell.control) != nullptr)
        return nameHeight() + knobSizeFor (cell.tier) + valueHeight();

    return nameHeight() + comboTallHeight();
}

int SpectralStretchEditor::cellWidthFor (const Cell& cell) const
{
    const auto font = juce::Font (juce::FontOptions (11.0f));

    if (dynamic_cast<juce::ComboBox*> (cell.control) != nullptr)
    {
        // Keep the selected text readable at the 800x450 minimum; the popup
        // always shows the full choice list, so a long non-selected item can
        // be ellipsised in the closed box. Pluck Curve's default 'Plucked
        // 1/h' is visible in the closed box at both sizes.
        if (cell.id == "pluckCurve")
            return compactNames ? 88 : 100;
        return compactNames ? 72 : 88;
    }

    if (auto* toggle = dynamic_cast<juce::ToggleButton*> (cell.control))
        return juce::jmax (72, textWidth (font, toggle->getButtonText()) + 32);

    int width = knobSizeFor (cell.tier);
    if (cell.name != nullptr)
        width = juce::jmax (width, textWidth (font, cell.name->getText()) + 4);
    return width;
}

int SpectralStretchEditor::columnWidth (const CellColumn& column) const
{
    int w = 0;
    for (const auto& cell : column)
    {
        w = juce::jmax (w, cellWidthFor (cell));
    }
    return w;
}

int SpectralStretchEditor::columnMinWidth (const CellColumn& column) const
{
    int w = 0;
    for (const auto& cell : column)
    {
        const int knob = dynamic_cast<juce::ToggleButton*> (cell.control) != nullptr
                       ? 24
                       : dynamic_cast<juce::ComboBox*> (cell.control) != nullptr
                           ? 56
                           : knobSizeFor (cell.tier);
        w = juce::jmax (w, knob);
    }
    return w;
}

int SpectralStretchEditor::columnContentHeight (const CellColumn& column) const
{
    int h = 0;
    for (const auto& cell : column)
        h += cellHeightFor (cell);
    return h;
}

int SpectralStretchEditor::groupContentWidth (const Group& group) const
{
    int w = 0;
    for (const auto& column : group.columns)
        w += columnWidth (column);
    return w;
}

int SpectralStretchEditor::groupContentHeight (const Group& group) const
{
    int h = 0;
    for (const auto& column : group.columns)
        h = juce::jmax (h, columnContentHeight (column));
    return h;
}

int SpectralStretchEditor::groupCardHeight (const Group& group) const
{
    return headerHeight() + kCardPadV * 2 + groupContentHeight (group);
}

void SpectralStretchEditor::layoutGroup (Group& group, juce::Rectangle<int> cardBounds)
{
    auto* card = group.card;
    card->setHeaderHeight (headerHeight());
    card->setBounds (cardBounds);

    auto content = card->getLocalBounds()
                       .withTrimmedTop (headerHeight())
                       .withTrimmedBottom (kCardPadV)
                       .reduced (kCardPadH, 0);
    if (content.getWidth() <= 0 || content.getHeight() <= 0)
        return;

    const int numColumns = (int) group.columns.size();
    if (numColumns <= 0)
        return;

    std::vector<int> widths ((size_t) numColumns, 0);
    std::vector<int> minWidths ((size_t) numColumns, 0);
    int natural = 0;
    for (int c = 0; c < numColumns; ++c)
    {
        widths[(size_t) c] = columnWidth (group.columns[(size_t) c]);
        minWidths[(size_t) c] = columnMinWidth (group.columns[(size_t) c]);
        natural += widths[(size_t) c];
    }

    // Cards get the full column width: distribute extra space between the
    // internal control columns (controls stay centred in their share).
    int extra = content.getWidth() - natural;
    if (extra >= 0)
    {
        const int each = extra / numColumns;
        for (auto& w : widths)
            w += each;
    }
    else
    {
        // Never let a card overflow its column: give back the surplus
        // proportionally while keeping each control column at knob width.
        int deficit = -extra;
        const auto reduce = [&] ()
        {
            bool progress = false;
            for (int c = 0; c < numColumns && deficit > 0; ++c)
            {
                if (widths[(size_t) c] > minWidths[(size_t) c])
                {
                    --widths[(size_t) c];
                    --deficit;
                    progress = true;
                }
            }
            return progress;
        };
        while (deficit > 0 && reduce()) {}
    }

    int x = content.getX();
    for (int c = 0; c < numColumns; ++c)
    {
        auto& column = group.columns[(size_t) c];
        const int colW = juce::jmax (1, widths[(size_t) c]);

        const int contentH = columnContentHeight (column);
        const int spare = juce::jmax (0, content.getHeight() - contentH);
        const int gapV = (int) column.size() > 0 ? spare / ((int) column.size() + 1) : 0;
        int y = content.getY() + gapV;

        for (auto& cell : column)
        {
            const int h = cellHeightFor (cell);
            layoutCell (cell, { x, y, colW, h });
            y += h + gapV;
        }
        x += colW;
    }
}

//==============================================================================
void SpectralStretchEditor::prepareCellMetrics()
{
    // (task 54) Standard cell metrics at every window size: compact text and
    // the three dial tiers. The zone may grow, but the cell text stays at the
    // same readable minimum (>= 9.5 px).
    knobScale = 0.0f;
    compactNames = true;
    for (auto* combo : combos)
        if (combo != nullptr)
        {
            combo->getProperties().set ("fontHeight", 9.5);
            combo->resized();
        }
}

// (task 59) MOTION carries four cells (Speed, Pitch, Grid, Hold). The normal 2-column
// packing (Speed/Grid | Pitch/Hold: 158 x 190 px) fits everywhere except the 800x450
// minimum, where the tallest card column would exceed the zone by 27 px. There the same
// cells reflow into 3 columns (Speed | Pitch | Grid+Hold: 206 x 142 px), trading 48 px of
// card width (the spectrograph minimum, R26) for the height. No component is rebuilt: only
// the Group's column assignment changes, so every attachment and test pointer stays valid.
void SpectralStretchEditor::reflowMotionColumns (int maxZoneH)
{
    Group* motion = nullptr;
    for (auto& g : groups)
        if (g.card != nullptr && g.card->getComponentID() == "group_motion")
            motion = &g;
    if (motion == nullptr || motion->flatCells.empty())
        return;

    auto pack = [&] (int n)
    {
        std::vector<CellColumn> cols ((size_t) n);
        std::vector<int> heights ((size_t) n, 0);
        for (const auto& cell : motion->flatCells)
        {
            int best = 0;
            for (int c = 1; c < n; ++c)
                if (heights[(size_t) c] < heights[(size_t) best])
                    best = c;
            cols[(size_t) best].push_back (cell);
            heights[(size_t) best] += cellHeightFor (cell);
        }
        motion->columns = std::move (cols);
    };

    pack (2);
    int tallest = 0;
    for (int c = 0; c < 4; ++c)
    {
        int columnH = 0;
        for (int g = kColumnStart[c]; g < kColumnStart[c + 1]; ++g)
            columnH += groupCardHeight (groups[(size_t) g]);
        tallest = juce::jmax (tallest, columnH);
    }
    if (tallest > maxZoneH)
        pack (3);
}

void SpectralStretchEditor::resized()
{
    // (task 54) The dial zone takes the space the window gives it. Its width
    // follows the four card columns' natural content width (so adding controls
    // widens it instead of clipping); any remaining width goes to the
    // spectrograph. Its height fills the region left below the waveform; the
    // waveform keeps a 22 % baseline that may shrink to its minimum only when
    // the cards need the space. No fixed 658x305 baseline is assumed.
    prepareCellMetrics();

    const int W = getWidth();
    const int H = getHeight();
    const int leftX = kPad;

    // (task 59) Reflow MOTION before anything measures the cards: 2 columns normally,
    // 3 only when the 2-column stack cannot fit the tallest zone the window allows.
    const int maxZoneH = H - 2 * kPad - kHeaderH - kGap - kWaveAbsMinH;
    reflowMotionColumns (maxZoneH);

    // Content-driven width: the four card columns' natural widths, bounded by
    // the room the spectrograph minimum leaves.
    int naturalW = 0;
    constexpr int kNumColumns = 4;
    if (! groups.empty())
        for (int c = 0; c < kNumColumns; ++c)
        {
            int columnW = 0;
            for (int g = kColumnStart[c]; g < kColumnStart[c + 1]; ++g)
                columnW = juce::jmax (columnW,
                                      groupContentWidth (groups[(size_t) g]) + 2 * kCardPadH);
            naturalW += columnW;
        }

    const int specW = juce::jmax (kSpecMinW, W - 2 * kPad - kGap - naturalW);
    const int zoneW = juce::jmax (1, W - 2 * kPad - kGap - specW);

    // Content-driven height: the tallest card column. Preferred is the region
    // left below the 22 % waveform; the waveform may shrink towards its
    // absolute minimum if the cards need more than that.
    int contentH = 0;
    if (! groups.empty())
        for (int c = 0; c < kNumColumns; ++c)
        {
            int columnH = 0;
            for (int g = kColumnStart[c]; g < kColumnStart[c + 1]; ++g)
                columnH += groupCardHeight (groups[(size_t) g]);
            contentH = juce::jmax (contentH, columnH);
        }

    const int preferredWaveH = juce::jmax (kWaveMinH,
                                           juce::roundToInt (0.22f * (float) H));
    const int preferredZoneH = H - 2 * kPad - kHeaderH - kGap - preferredWaveH;
    // (task 51) When the cards themselves set the zone height, leave one kGap for the
    // inter-card spacing, otherwise the cards touch and the layout's ordering breaks. The
    // waveform then shrinks towards kWaveAbsMinH (task 54 allows that: the cards need the
    // space), and only at the minimum window size.
    const int zoneH = juce::jlimit (1, juce::jmax (1, maxZoneH),
                                    juce::jmax (preferredZoneH, contentH + kGap));
    const int waveH = juce::jmax (1, H - 2 * kPad - kHeaderH - kGap - zoneH);

    // Header: product name + live engine status above the displays.
    // (task 34) The compact HELP toggle sits at the right end of the header;
    // the status readout keeps the remaining width and stays right-aligned.
    auto header = juce::Rectangle<int> (leftX, kPad, zoneW, kHeaderH);
    titleLabel.setBounds (header.removeFromLeft (juce::jmin (320, header.getWidth() / 2)));
    helpButton.setBounds (header.removeFromRight (56).reduced (0, 1));
    statusLabel.setBounds (header);

    // Waveform above the dial zone (the whole-buffer display).
    const int waveY = kPad + kHeaderH;
    waveform.setBounds (leftX, waveY, zoneW, waveH);

    // The single bounded, scroll-free control region below the waveform.
    dialZone.setBounds (leftX, waveY + waveH + kGap, zoneW, zoneH);
    controlsArea = dialZone.getBounds();

    // Spectrograph: full-height right strip (at least kSpecMinW wide).
    const int specX = leftX + zoneW + kGap;
    spectrograph.setBounds (specX, kPad, juce::jmax (1, W - kPad - specX),
                            juce::jmax (1, H - 2 * kPad));

    // (task 34) The help overlay covers the editor (it paints in editor
    // coordinates); a resize dismisses any open nearby dialog.
    helpOverlay.setBounds (getLocalBounds());
    if (helpMode)
        hideHelpDialog();

    if (groups.empty())
        return;

    // (task 54) The card packing is recomputed on every resize from the zone's
    // current bounds; it is a handful of rectangles per group (cheap, and the
    // paint path stays lock-free).
    layoutDialZone();
    if (helpMode)
        refreshHelpHighlights();
}

void SpectralStretchEditor::layoutDialZone()
{
    if (groups.empty())
        return;

    // Lay the cards out in dial-zone-local coordinates; the zone may be any
    // size the window gives it (task 54).
    const juce::Rectangle<int> area = dialZone.getLocalBounds();

    // Four grouped columns of cards. Natural widths come from the card
    // contents; the leftover width is shared equally between the columns.
    constexpr int kNumColumns = 4;
    int naturalWidth[kNumColumns] = { 0, 0, 0, 0 };
    int minimumWidth[kNumColumns] = { 0, 0, 0, 0 };
    for (int c = 0; c < kNumColumns; ++c)
    {
        for (int g = kColumnStart[c]; g < kColumnStart[c + 1]; ++g)
        {
            const auto& group = groups[(size_t) g];
            int minW = 2 * kCardPadH;
            for (const auto& column : group.columns)
                minW += columnMinWidth (column);
            naturalWidth[c] = juce::jmax (naturalWidth[c],
                                          groupContentWidth (group) + 2 * kCardPadH);
            minimumWidth[c] = juce::jmax (minimumWidth[c], minW);
        }
    }

    int totalWidth = 0;
    for (int w : naturalWidth)
        totalWidth += w;

    int columnX[kNumColumns] = { 0, 0, 0, 0 };
    int columnW[kNumColumns] = { 0, 0, 0, 0 };
    if (totalWidth <= area.getWidth())
    {
        const int slack = area.getWidth() - totalWidth;
        for (int c = 0; c < kNumColumns; ++c)
            columnW[c] = naturalWidth[c] + slack / kNumColumns;
    }
    else
    {
        // Content wider than the zone: keep each control column at its knob
        // width and shrink proportionally, so no control is clipped.
        const float factor = (float) area.getWidth() / (float) totalWidth;
        int sum = 0;
        for (int c = 0; c < kNumColumns; ++c)
        {
            columnW[c] = juce::jmax (minimumWidth[c],
                                     juce::roundToInt ((float) naturalWidth[c] * factor));
            sum += columnW[c];
        }
        int deficit = sum - area.getWidth();
        while (deficit > 0)
        {
            bool progress = false;
            for (int c = 0; c < kNumColumns && deficit > 0; ++c)
                if (columnW[c] > minimumWidth[c])
                {
                    --columnW[c];
                    --deficit;
                    progress = true;
                }
            if (! progress)
                break;
        }
    }

    // The right-most column absorbs the integer division remainder.
    int x = area.getX();
    for (int c = 0; c < kNumColumns; ++c)
    {
        columnX[c] = x;
        if (c == kNumColumns - 1)
            columnW[c] = juce::jmax (1, area.getRight() - x);
        x += columnW[c];
    }

    for (int c = 0; c < kNumColumns; ++c)
    {
        std::vector<Group*> columnGroups;
        for (int g = kColumnStart[c]; g < kColumnStart[c + 1]; ++g)
            columnGroups.push_back (&groups[(size_t) g]);

        const int n = (int) columnGroups.size();
        std::vector<int> heights ((size_t) n, 0);
        int totalHeight = 0;
        for (int i = 0; i < n; ++i)
        {
            heights[(size_t) i] = groupCardHeight (*columnGroups[(size_t) i]);
            totalHeight += heights[(size_t) i];
        }

        const int slack = juce::jmax (0, area.getHeight() - totalHeight);
        const int gap = n + 1 > 0 ? slack / (n + 1) : 0;

        int y = area.getY() + gap;
        for (int i = 0; i < n; ++i)
        {
            const int h = heights[(size_t) i];
            layoutGroup (*columnGroups[(size_t) i], { columnX[c], y, columnW[c], h });
            y += h + gap;
        }
    }

    // (task 34) The cell/control bounds moved: refresh the highlight rings.
    if (helpMode)
        refreshHelpHighlights();
}
