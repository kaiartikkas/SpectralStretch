#include "UiEditor.h"
#include "PluginProcessor.h"
#include "UiHelpText.h"

#include <array>

// Task 34 — GUI help mode. UI only: the mode, the highlight rings and the
// nearby dialog never touch the APVTS or the engine. The editor listens to its
// whole component tree, so a hover anywhere in a cell (including its name and
// value labels) resolves to the bound control and a click anywhere dismisses.

juce::Rectangle<int> SpectralStretchEditor::cellBoundsInEditor (const Cell& cell) const
{
    juce::Rectangle<int> r;
    if (cell.control != nullptr)
        r = getLocalArea (cell.control, cell.control->getLocalBounds());
    if (cell.name != nullptr)
        r = r.getUnion (getLocalArea (cell.name, cell.name->getLocalBounds()));
    if (cell.value != nullptr)
        r = r.getUnion (getLocalArea (cell.value, cell.value->getLocalBounds()));
    return r;
}

const SpectralStretchEditor::Cell* SpectralStretchEditor::findCellAt (juce::Point<int> positionInEditor) const
{
    for (const auto& group : groups)
        for (const auto& column : group.columns)
            for (const auto& cell : column)
                if (cell.control != nullptr
                    && cellBoundsInEditor (cell).expanded (2).contains (positionInEditor))
                    return &cell;
    return nullptr;
}

juce::Rectangle<int> SpectralStretchEditor::helpDialogBounds (juce::Rectangle<int> hoveredCell) const
{
    // Small card that fits the current dial zone (task 54: no fixed zone size).
    // It is placed on whichever side of the hovered cell fits inside the zone
    // without covering it; the zone is the control area, so the displays are
    // never covered either.
    constexpr int w = 250, h = 92, gap = 6;
    const auto zone = dialZone.getBounds();
    const auto safe = hoveredCell.expanded (1, 1);

    auto clampToZone = [&] (juce::Rectangle<int> r)
    {
        const int minX = zone.getX() + 2;
        const int minY = zone.getY() + 2;
        const int maxX = juce::jmax (minX, zone.getRight() - r.getWidth() - 2);
        const int maxY = juce::jmax (minY, zone.getBottom() - r.getHeight() - 2);
        r.setX (juce::jlimit (minX, maxX, r.getX()));
        r.setY (juce::jlimit (minY, maxY, r.getY()));
        return r;
    };

    const std::array<juce::Rectangle<int>, 4> candidates {{
        { hoveredCell.getCentreX() - w / 2, hoveredCell.getY() - h - gap, w, h },       // above
        { hoveredCell.getCentreX() - w / 2, hoveredCell.getBottom() + gap, w, h },      // below
        { hoveredCell.getX() - w - gap, hoveredCell.getCentreY() - h / 2, w, h },       // left
        { hoveredCell.getRight() + gap, hoveredCell.getCentreY() - h / 2, w, h },       // right
    }};

    for (const auto& candidate : candidates)
    {
        const auto r = clampToZone (candidate);
        if (zone.contains (r) && ! r.intersects (safe))
            return r;
    }

    // Fallback: a free corner of the zone (still never over the hovered cell).
    const auto inner = zone.reduced (2);
    const int left = inner.getX();
    const int right = juce::jmax (left, inner.getRight() - w);
    const int top = inner.getY();
    const int bottom = juce::jmax (top, inner.getBottom() - h);
    const std::array<juce::Rectangle<int>, 4> corners {{
        { left, top, w, h }, { right, top, w, h },
        { left, bottom, w, h }, { right, bottom, w, h },
    }};

    for (const auto& r : corners)
        if (zone.contains (r) && ! r.intersects (safe))
            return r;

    return clampToZone (candidates[2]);
}

void SpectralStretchEditor::setHelpTooltipsSuppressed (bool suppressed)
{
    for (auto& group : groups)
        for (auto& column : group.columns)
            for (auto& cell : column)
            {
                const auto text = suppressed
                                    ? juce::String()
                                    : SpectralStretchAudioProcessor::getParameterTooltip (cell.id);

                if (auto* tip = dynamic_cast<juce::SettableTooltipClient*> (cell.control))
                    tip->setTooltip (text);
                if (cell.name != nullptr)
                    cell.name->setTooltip (text);
                if (cell.value != nullptr)
                    cell.value->setTooltip (text);
            }
}

void SpectralStretchEditor::refreshHelpHighlights()
{
    std::vector<juce::Rectangle<int>> rings;

    for (auto& group : groups)
    {
        if (group.card == nullptr)
            continue;

        // Keep each ring inside its card: the cards are not clipped, and a
        // ring that crossed the border would look like a card overflow.
        const auto cardBounds = getLocalArea (group.card, group.card->getLocalBounds());

        for (auto& column : group.columns)
            for (auto& cell : column)
            {
                if (cell.control == nullptr)
                    continue;

                cell.control->getProperties().set ("helpHighlight", helpMode);
                if (cell.name != nullptr)
                    cell.name->getProperties().set ("helpHighlight", helpMode);
                if (cell.value != nullptr)
                    cell.value->getProperties().set ("helpHighlight", helpMode);

                if (helpMode)
                {
                    const auto ring = cellBoundsInEditor (cell)
                                          .expanded (2)
                                          .getIntersection (cardBounds);
                    if (! ring.isEmpty())
                        rings.push_back (ring);
                }
            }
    }

    const bool hasRings = ! rings.empty();
    helpOverlay.setHighlights (std::move (rings));
    helpOverlay.setActive (helpMode && hasRings);
}

void SpectralStretchEditor::setHelpMode (bool shouldBeOn)
{
    if (helpMode == shouldBeOn)
    {
        helpButton.setToggleState (shouldBeOn, juce::dontSendNotification);
        return;
    }

    helpMode = shouldBeOn;
    helpButton.setToggleState (shouldBeOn, juce::dontSendNotification);
    setHelpTooltipsSuppressed (helpMode);
    refreshHelpHighlights();

    if (! helpMode)
        hideHelpDialog();
}

bool SpectralStretchEditor::isControlHelpHighlighted (const juce::String& parameterID) const
{
    for (const auto& group : groups)
        for (const auto& column : group.columns)
            for (const auto& cell : column)
                if (cell.id == parameterID && cell.control != nullptr)
                    return (bool) cell.control->getProperties()
                                       .getWithDefault ("helpHighlight", false);
    return false;
}

void SpectralStretchEditor::showHelpFor (const juce::String& parameterID)
{
    if (! helpMode)
        return;

    for (const auto& group : groups)
        for (const auto& column : group.columns)
            for (const auto& cell : column)
            {
                if (cell.id != parameterID || cell.control == nullptr)
                    continue;

                const auto text = UiHelpText::forParameter (parameterID);
                if (text.isEmpty())
                    return;

                const auto bounds = helpDialogBounds (cellBoundsInEditor (cell));
                helpDialog.showFor (parameterID, UiControlSpec::shortName (parameterID),
                                    text, bounds);
                return;
            }
}

void SpectralStretchEditor::hideHelpDialog()
{
    helpDialog.hidePanel();
}

void SpectralStretchEditor::mouseMove (const juce::MouseEvent& event)
{
    if (! helpMode)
        return;

    const auto position = event.getEventRelativeTo (this).getPosition();
    if (const auto* cell = findCellAt (position))
        showHelpFor (cell->id);
    else
        hideHelpDialog();
}

void SpectralStretchEditor::mouseExit (const juce::MouseEvent& event)
{
    if (! helpMode)
        return;

    // Moving between two cells sends an exit before the next move; only clear
    // the dialog when the pointer is no longer over any cell.
    const auto position = event.getEventRelativeTo (this).getPosition();
    if (findCellAt (position) == nullptr)
        hideHelpDialog();
}

void SpectralStretchEditor::mouseDown (const juce::MouseEvent&)
{
    // Clicking anywhere in the control zone dismisses the nearby dialog; the
    // mode stays on, so the next hover shows it again.
    if (helpMode)
        hideHelpDialog();
}
