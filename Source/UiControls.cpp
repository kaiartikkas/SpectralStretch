#include "UiControls.h"

#include <cmath>

namespace UiControls
{
    //==========================================================================
    // UiBound — parameter binding + value get/set
    //==========================================================================
    UiBound::UiBound (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
        : apvts (&a),
          param (a.getParameter (parameterId)),
          paramId (parameterId)
    {
        apvts->addParameterListener (paramId, this);
    }

    UiBound::~UiBound()
    {
        apvts->removeParameterListener (paramId, this);
    }

    float UiBound::getValue() const
    {
        return param != nullptr ? param->getValue() : 0.0f;
    }

    void UiBound::setValue (float normalisedValue)
    {
        if (param != nullptr)
            param->setValueNotifyingHost (normalisedValue);
    }

    float UiBound::getDefaultValue() const
    {
        return param != nullptr ? param->getDefaultValue() : 0.0f;
    }

    juce::String UiBound::getText() const
    {
        return param != nullptr ? param->getCurrentValueAsText() : juce::String();
    }

    void UiBound::parameterChanged (const juce::String&, float)
    {
        repaint();
    }

    //==========================================================================
    // UiSquareKnob
    //==========================================================================
    void UiSquareKnob::paint (juce::Graphics& g)
    {
        auto bounds = getLocalBounds();
        const int readoutHeight = std::max (UiTheme::s1 + 12, (int) UiTheme::readoutFont().getHeight());
        auto readout = bounds.removeFromBottom (readoutHeight);
        auto track = bounds;

        // Square track: flat panel fill, 1px border (accent on hover).
        g.setColour (UiTheme::panel);
        g.fillRect (track);
        g.setColour (hovered ? UiTheme::accent : UiTheme::line);
        g.drawRect (track, 1);

        const auto centre = track.getCentre().toFloat();
        const float minEdge = (float) std::min (track.getWidth(), track.getHeight());
        const int handleSize = std::max (6, (int) (minEdge * 0.24f));
        const float radius = minEdge * 0.5f - (float) handleSize * 0.5f - 1.0f;

        // The handle rotates between the two bottom corner detents: 270° of
        // travel (135° → 405°), no full turn. Screen coords: y grows down, so
        // 135° is bottom-left and 45° (+360) is bottom-right.
        const float f = juce::jmap (getValue(), 0.0f, 1.0f, 0.0f, 1.0f);
        const float theta = juce::degreesToRadians (135.0f + 270.0f * f);
        const auto handleCentre = centre
            + radius * juce::Point<float> (std::cos (theta), std::sin (theta));

        auto notch = [&g, &centre, minEdge] (float angleDegrees)
        {
            const auto a = juce::degreesToRadians (angleDegrees);
            const auto dir = juce::Point<float> (std::cos (a), std::sin (a));
            const auto inner = centre + dir * (minEdge * 0.5f - 8.0f);
            const auto outer = centre + dir * (minEdge * 0.5f - 3.0f);
            g.setColour (UiTheme::line);
            g.drawLine (inner.x, inner.y, outer.x, outer.y, 1.0f);
        };
        notch (135.0f);    // corner detent, value 0
        notch (45.0f);     // corner detent, value 1
        if (bipolar)
            notch (270.0f); // centre detent (bipolar default)

        // The single accent tick from the centre to the handle, then the
        // square handle: accent fill, 1px bg outline.
        g.setColour (UiTheme::accent);
        g.drawLine (centre.x, centre.y, handleCentre.x, handleCentre.y, 1.0f);
        const auto handle = juce::Rectangle<int> ((int) std::round (handleCentre.x - (float) handleSize * 0.5f),
                                                  (int) std::round (handleCentre.y - (float) handleSize * 0.5f),
                                                  handleSize, handleSize);
        g.setColour (UiTheme::accent);
        g.fillRect (handle);
        g.setColour (UiTheme::bg);
        g.drawRect (handle, 1);

        // Numeric readout: accent when non-default, muted at the default.
        const bool atDefault = std::abs (getValue() - getDefaultValue()) < 1e-6f;
        UiTheme::drawText (g, getText(), readout.toFloat(), UiTheme::readoutFont(),
                           atDefault ? UiTheme::muted : UiTheme::accent);
    }

    void UiSquareKnob::mouseDown (const juce::MouseEvent& e)
    {
        if (e.getNumberOfClicks() > 1)
        {
            setValue (getDefaultValue());   // double-click: reset to default
            return;
        }

        if (e.mods.isRightButtonDown())
        {
            typeValueIn();                  // right-click: type the value
            return;
        }

        dragging = true;
        dragStartValue = getValue();
        dragStartY = e.getPosition().y;
    }

    void UiSquareKnob::mouseDrag (const juce::MouseEvent& e)
    {
        if (! dragging)
            return;
        // Vertical drag: up increases the value, 200 px = full range.
        setValue (dragStartValue + (float) (dragStartY - e.getPosition().y) * 0.005f);
    }

    void UiSquareKnob::mouseUp (const juce::MouseEvent&)
    {
        dragging = false;
    }

    void UiSquareKnob::mouseMove (const juce::MouseEvent&)
    {
        if (! hovered)
        {
            hovered = true;
            repaint();
        }
    }

    void UiSquareKnob::mouseExit (const juce::MouseEvent&)
    {
        if (hovered)
        {
            hovered = false;
            repaint();
        }
    }

    void UiSquareKnob::typeValueIn()
    {
        // A single TextEditor row in a popup menu — the JUCE 8 way of
        // host-free "type the value" (still themed, still radius-0).
        struct ValueItem : public juce::PopupMenu::CustomComponent
        {
            explicit ValueItem (juce::TextEditor& ed)
                : juce::PopupMenu::CustomComponent (false),
                  editor (ed)
            {
                addAndMakeVisible (editor);
            }

            void getIdealSize (int& idealWidth, int& idealHeight) override
            {
                idealWidth = 160;
                idealHeight = 24;
            }

            void resized() override
            {
                editor.setBounds (getLocalBounds().reduced (4, 2));
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (UiTheme::panel);
            }

        private:
            juce::TextEditor& editor;
        };

        // The menu runs asynchronously (modal loops are not permitted in
        // plugin builds), so the editor commits itself on Enter or on
        // focus loss; the callback keeps the editor alive while open.
        // shared_ptr (not unique) because the async callback must store it
        // in a std::function, which requires a copy-constructible target.
        auto editor = std::make_shared<juce::TextEditor>();
        editor->setMultiLine (false);
        editor->setCaretVisible (true);
        editor->setScrollbarsShown (false);
        editor->setFont (UiTheme::readoutFont());
        editor->setColour (juce::TextEditor::backgroundColourId, UiTheme::panel);
        editor->setColour (juce::TextEditor::textColourId, UiTheme::text);
        editor->setColour (juce::TextEditor::highlightColourId, UiTheme::accent);
        editor->setText (getText());
        auto* ed = editor.get();   // kept alive by the async callback below
        auto commit = [this, ed]
        {
            const auto typed = ed->getText().trim();
            if (typed.isNotEmpty())
                setValue (typed.getFloatValue());
        };
        editor->onReturnKey = [commit] { commit(); };
        editor->onFocusLost = [commit] { commit(); };

        juce::PopupMenu menu;
        menu.addCustomItem (-1, std::make_unique<ValueItem> (*editor), nullptr, "Value");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (*this).withMousePosition(),
                            [editor = std::move(editor)] (int) {});
    }

    //==========================================================================
    // UiMeter
    //==========================================================================
    void UiMeter::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds();
        const int barWidth = std::min (28, std::max (8, bounds.getWidth() / 3));
        auto bar = bounds.withWidth (std::max (2, barWidth));
        auto inner = bar.reduced (1);

        // Bar: panel fill, accent from the bottom up to the value.
        g.setColour (UiTheme::panel);
        g.fillRect (bar);
        const float v = juce::jmap (getValue(), 0.0f, 1.0f, 0.0f, 1.0f);
        const int h = (int) (inner.getHeight() * v);
        if (h > 0)
        {
            g.setColour (UiTheme::accent);
            g.fillRect (inner.getX(), inner.getBottom() - h, inner.getWidth(), h);
        }

        // 1px line grid at 25 / 50 / 75 %.
        g.setColour (UiTheme::line);
        for (int pct = 25; pct <= 75; pct += 25)
            g.fillRect (inner.getX(), inner.getY() + (int) (inner.getHeight() * pct / 100),
                        inner.getWidth(), 1);

        g.setColour (UiTheme::line);
        g.drawRect (bar, 1);

        // Value readout beside the bar.
        auto readout = bounds.withX (bar.getRight() + UiTheme::s2).withRight (bounds.getRight());
        UiTheme::drawText (g, getText(), readout.toFloat(), UiTheme::readoutFont(), UiTheme::text);
    }

    void UiMeter::mouseDown (const juce::MouseEvent& e)
    {
        if (e.getNumberOfClicks() > 1)
        {
            setValue (getDefaultValue());   // double-click: reset to the default
            return;
        }

        dragging = true;
        dragStartValue = getValue();
        dragStartY = e.getPosition().y;
    }

    void UiMeter::mouseDrag (const juce::MouseEvent& e)
    {
        if (! dragging)
            return;
        // Vertical drag, same feel as the knob: up increases, 200 px = full range.
        setValue (dragStartValue + (float) (dragStartY - e.getPosition().y) * 0.005f);
    }

    void UiMeter::mouseUp (const juce::MouseEvent&)
    {
        dragging = false;
    }

    //==========================================================================
    // UiSwitch
    //==========================================================================
    void UiSwitch::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds();
        // On = the bound value is greater than 0 (task 15: on/off+level pair —
        // any non-zero level is "live"); identical to >= 0.5 for a 0/1 bool.
        const bool on = getValue() > 0.0f;

        // Track: accent fill when on, muted when off, 1px border.
        g.setColour (on ? UiTheme::accent : UiTheme::muted);
        g.fillRect (bounds);
        g.setColour (hovered ? UiTheme::accent : UiTheme::line);
        g.drawRect (bounds, 1);

        // The bg square slides left (off) / right (on).
        const int k = std::max (2, bounds.getHeight() - 2);
        const int x = on ? bounds.getRight() - 1 - k : bounds.getX() + 1;
        g.setColour (UiTheme::bg);
        g.fillRect (x, bounds.getY() + 1, k, k);
    }

    void UiSwitch::mouseDown (const juce::MouseEvent&)
    {
        // Toggle: on (value > 0) -> off (0); off -> on (full value).
        setValue (getValue() > 0.0f ? 0.0f : 1.0f);
    }

    void UiSwitch::mouseMove (const juce::MouseEvent&)
    {
        if (! hovered)
        {
            hovered = true;
            repaint();
        }
    }

    void UiSwitch::mouseExit (const juce::MouseEvent&)
    {
        if (hovered)
        {
            hovered = false;
            repaint();
        }
    }

    //==========================================================================
    // UiSegmented
    //==========================================================================
    UiSegmented::UiSegmented (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
        : UiBound (a, parameterId)
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (getParameter()))
            choices = choice->choices;

        // §1.4 fallback, required by the spec: when a cell label doesn't fit
        // the cell width, a themed juce::ComboBox takes over. It stays
        // radius-0 and uses only the six tokens (its colour overrides below).
        fallback.setEditableText (false);
        fallback.setJustificationType (juce::Justification::centredLeft);
        fallback.setColour (juce::ComboBox::backgroundColourId, UiTheme::panel);
        fallback.setColour (juce::ComboBox::textColourId, UiTheme::text);
        fallback.setColour (juce::ComboBox::arrowColourId, UiTheme::muted);
        fallback.setColour (juce::ComboBox::outlineColourId, UiTheme::line);
        if (! choices.isEmpty())
        {
            fallback.addItemList (choices, 1);
            fallback.setSelectedItemIndex ((int) std::round ((double) getValue()), juce::dontSendNotification);
        }
        fallback.onChange = [this]
        {
            const int idx = fallback.getSelectedItemIndex();
            if (idx >= 0)
                setValue ((float) idx);
        };
        fallback.setVisible (false);
        addChildComponent (fallback);
    }

    void UiSegmented::paint (juce::Graphics& g)
    {
        if (useFallback)
        {
            g.fillAll (UiTheme::bg);   // the themed ComboBox paints itself
            return;
        }

        const auto bounds = getLocalBounds();
        const int n = std::max (1, choices.size());
        const int selected = (int) std::round ((double) getValue());
        const int cw = bounds.getWidth() / n;

        auto cellAt = [&bounds, n, cw] (int i)
        {
            const int x = bounds.getX() + i * cw;
            return bounds.withX (x).withWidth (i == n - 1 ? bounds.getRight() - x : cw);
        };

        g.setColour (UiTheme::panel);
        g.fillRect (bounds);
        if (selected >= 0 && selected < n)
        {
            g.setColour (UiTheme::accent);
            g.fillRect (cellAt (selected));
        }
        g.setColour (UiTheme::line);   // 1px dividers between equal cells
        for (int i = 1; i < n; ++i)
            g.fillRect (cellAt (i).getX(), bounds.getY(), 1, bounds.getHeight());
        for (int i = 0; i < n; ++i)
            UiTheme::drawText (g, i < choices.size() ? choices[i] : juce::String (i),
                               cellAt (i).toFloat(), UiTheme::labelFont(),
                               i == selected ? UiTheme::bg : UiTheme::text);
        g.setColour (hoverCell >= 0 ? UiTheme::accent : UiTheme::line);
        g.drawRect (bounds, 1);
    }

    void UiSegmented::resized()
    {
        // The §1.4 fallback trigger: a label wider than its cell.
        useFallback = false;
        if (! choices.isEmpty())
        {
            const int cellW = std::max (1, getWidth() / choices.size());
            const auto font = UiTheme::labelFont();
            for (const auto& label : choices)
            {
                if (juce::GlyphArrangement::getStringWidthInt (font, label) + 2 * UiTheme::s1 > cellW)
                {
                    useFallback = true;
                    break;
                }
            }
        }
        fallback.setVisible (useFallback);
        if (useFallback)
            fallback.setBounds (getLocalBounds());
    }

    void UiSegmented::mouseDown (const juce::MouseEvent& e)
    {
        if (useFallback)
            return;   // the ComboBox handles clicks itself
        const int n = choices.size();
        if (n == 0)
            return;
        const int cw = std::max (1, getWidth() / n);
        const int cell = std::min (n - 1, (e.getPosition().x - getLocalBounds().getX()) / cw);
        setValue ((float) cell);
    }

    void UiSegmented::mouseMove (const juce::MouseEvent& e)
    {
        int cell = -1;
        if (! useFallback && ! choices.isEmpty())
        {
            const int cw = std::max (1, getWidth() / choices.size());
            cell = std::min ((int) choices.size() - 1,
                             (e.getPosition().x - getLocalBounds().getX()) / cw);
        }
        if (cell != hoverCell)
        {
            hoverCell = cell;
            repaint();
        }
    }

    void UiSegmented::mouseExit (const juce::MouseEvent&)
    {
        if (hoverCell != -1)
        {
            hoverCell = -1;
            repaint();
        }
    }

    void UiSegmented::parameterChanged (const juce::String& id, float newValue)
    {
        if (useFallback && fallback.getNumItems() > 0)
            fallback.setSelectedItemIndex ((int) std::round ((double) newValue), juce::dontSendNotification);
        UiBound::parameterChanged (id, newValue);
    }

    //==========================================================================
    // UiStepper
    //==========================================================================
    UiStepper::UiStepper (juce::AudioProcessorValueTreeState& a, const juce::String& parameterId)
        : UiBound (a, parameterId)
    {
        field.setMultiLine (false);
        field.setCaretVisible (true);
        field.setScrollbarsShown (false);
        field.setFont (UiTheme::readoutFont());
        field.setColour (juce::TextEditor::backgroundColourId, UiTheme::panel);
        field.setColour (juce::TextEditor::textColourId, UiTheme::text);
        field.setColour (juce::TextEditor::highlightColourId, UiTheme::accent);
        field.onReturnKey  = [this] { commitText(); };
        field.onEscapeKey  = [this] { field.setText (getText(), false); };
        field.onFocusLost  = [this] { commitText(); };
        // Show the current value (the parameter's default) on first paint —
        // parameterChanged only fires on later changes (task 15).
        field.setText (getText(), false);
        // addAndMakeVisible — JUCE 8 children are invisible until made
        // visible (task 01; architecture.md §5).
        addAndMakeVisible (field);
    }

    void UiStepper::paint (juce::Graphics& g)
    {
        // Three sharp rectangles: [-] [value] [+].
        auto drawButton = [this, &g] (const juce::Rectangle<int>& r, bool hovered, bool pressed)
        {
            g.setColour (pressed ? UiTheme::accent : UiTheme::panel);
            g.fillRect (r);
            g.setColour (hovered ? UiTheme::accent : UiTheme::line);
            g.drawRect (r, 1);
            g.setColour (pressed ? UiTheme::bg : UiTheme::text);
            g.setFont (UiTheme::labelFont());
        };

        drawButton (minusRect, hoverMinus, pressMinus);
        g.drawText ("-", minusRect, juce::Justification::centred);
        drawButton (plusRect, hoverPlus, pressPlus);
        g.drawText ("+", plusRect, juce::Justification::centred);

        // The value field paints its own panel fill; this is its 1px border.
        g.setColour (UiTheme::line);
        g.drawRect (valueRect, 1);
    }

    void UiStepper::resized()
    {
        auto bounds = getLocalBounds();
        const int button = std::min (bounds.getWidth() / 3, bounds.getHeight());
        minusRect = bounds.removeFromLeft (std::max (1, button));
        plusRect  = bounds.removeFromRight (std::max (1, button));
        valueRect = bounds;
        field.setBounds (valueRect.reduced (1, 1));
    }

    void UiStepper::mouseDown (const juce::MouseEvent& e)
    {
        const auto p = e.getPosition();
        if (minusRect.contains (p))
        {
            pressMinus = true;
            step (-1);
            startTimer (120);   // long-press repeats
            repeatDirection = -1;
        }
        else if (plusRect.contains (p))
        {
            pressPlus = true;
            step (1);
            startTimer (120);
            repeatDirection = 1;
        }
        else if (valueRect.contains (p))
        {
            field.grabKeyboardFocus();   // click / double-click: edit the value
            field.selectAll();
        }
        repaint();
    }

    void UiStepper::mouseUp (const juce::MouseEvent&)
    {
        pressMinus = pressPlus = false;
        stopTimer();
        repeatDirection = 0;
        repaint();
    }

    void UiStepper::mouseMove (const juce::MouseEvent& e)
    {
        const bool m = minusRect.contains (e.getPosition());
        const bool p = plusRect.contains (e.getPosition());
        if (m != hoverMinus || p != hoverPlus)
        {
            hoverMinus = m;
            hoverPlus = p;
            repaint();
        }
    }

    void UiStepper::mouseExit (const juce::MouseEvent&)
    {
        if (hoverMinus || hoverPlus)
        {
            hoverMinus = hoverPlus = false;
            repaint();
        }
    }

    void UiStepper::step (int direction)
    {
        // Step 1 in the parameter's own units (raw value, not normalised).
        if (getParameter() == nullptr)
            return;
        const auto base = field.getText().trim().isNotEmpty() ? field.getText().trim() : getText();
        const auto next = juce::String (base.getFloatValue() + (double) direction);
        setValue (getParameter()->getValueForText (next));
        field.setText (getText(), false);
    }

    void UiStepper::commitText()
    {
        const auto typed = field.getText().trim();
        if (typed.isNotEmpty() && getParameter() != nullptr)
            setValue (getParameter()->getValueForText (typed));
        field.setText (getText(), false);
    }

    void UiStepper::parameterChanged (const juce::String& id, float)
    {
        if (! field.hasKeyboardFocus (false))
            field.setText (getText(), false);
        UiBound::parameterChanged (id, 0.0f);
    }

    void UiStepper::timerCallback()
    {
        if (repeatDirection != 0)
            step (repeatDirection);
    }

    //==========================================================================
    // UiSectionPanel
    //==========================================================================
    int UiSectionPanel::addRow (juce::Component& row)
    {
        // Non-owning: the panel displays the row; the caller (the editor)
        // owns it. This OwnedArray-free build has no takeOwnership option,
        // and an owning add would double-delete a member row on shutdown.
        // Task 01 (root cause A, part 2): the row must actually be a child
        // component of the panel — before the fix this only tracked it for
        // layout, so the row (and every control inside it) was outside the
        // paint tree entirely: never painted, never receiving mouse events.
        // addAndMakeVisible(Component&) is the non-owning overload, so
        // ownership stays with the editor as documented.
        addAndMakeVisible (&row);
        rows.add (&row);
        return rows.size() - 1;
    }

    void UiSectionPanel::paint (juce::Graphics& g)
    {
        auto bounds = getLocalBounds();
        g.fillAll (UiTheme::bg);
        auto titleRect = bounds.removeFromTop (UiTheme::titleRowHeight);
        UiTheme::drawSectionTitle (g, titleRect.toFloat(), title);
        UiTheme::drawSharpBox (g, bounds, UiTheme::panel, UiTheme::line);
    }

    void UiSectionPanel::resized()
    {
        auto bounds = getLocalBounds();
        bounds.removeFromTop (UiTheme::titleRowHeight);
        const auto inner = bounds.reduced (UiTheme::s3);
        int y = inner.getY();
        for (int i = 0; i < rows.size(); ++i)
        {
            rows[i]->setBounds (inner.getX(), y, inner.getWidth(), UiTheme::rowHeight);
            y += UiTheme::rowHeight + UiTheme::s2;
        }
    }
}
