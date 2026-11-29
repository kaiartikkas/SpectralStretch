#include "UiEditor.h"
#include "PluginProcessor.h"

namespace
{
    constexpr int kGridColumns  = 10;
    constexpr int kNameHeight   = 11;
    constexpr int kValueHeight  = 11;
    constexpr int kHeaderHeight = 28;
    constexpr int kPad          = 8;
    constexpr int kGap          = 6;
    constexpr int kComboMax     = 24;

    // (task 20) Tier diameters at the 1120x640 default and the 800x450
    // minimum. Everything between interpolates; the window never shrinks
    // the dials below the minimum set.
    constexpr int kHeroDefault = 128, kHeroMin = 96;
    constexpr int kLargeDefault = 92, kLargeMin = 68;
    constexpr int kMediumDefault = 72, kMediumMin = 56;
    constexpr int kSmallDefault = 56, kSmallMin = 44;

    int lerpSize (int lo, int hi, float t)
    {
        return juce::roundToInt ((float) lo + ((float) hi - (float) lo) * t);
    }
}

SpectralStretchEditor::SpectralStretchEditor (SpectralStretchAudioProcessor& p)
    : juce::AudioProcessorEditor (&p), processor (p), waveform (p)
{
    setComponentID ("editor");
    setLookAndFeel (&lookAndFeel);
    setOpaque (true);
    setResizable (true, true);
    setResizeLimits (800, 450, 4096, 2400);

    titleLabel.setText ("SPECTRALSTRETCH", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (17.0f)).boldened());
    titleLabel.setColour (juce::Label::textColourId, UiTheme::text);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (10.0f)));
    statusLabel.setColour (juce::Label::textColourId, UiTheme::muted);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel);

    addAndMakeVisible (waveform);
    addAndMakeVisible (spectrograph);

    buildLayout();

    setSize (1120, 640);
    updateReadouts();
    startTimerHz (20);
}

SpectralStretchEditor::~SpectralStretchEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

int SpectralStretchEditor::knobSizeFor (Tier tier) const
{
    switch (tier)
    {
        case Tier::hero:   return lerpSize (kHeroMin, kHeroDefault, knobScale);
        case Tier::large:  return lerpSize (kLargeMin, kLargeDefault, knobScale);
        case Tier::medium: return lerpSize (kMediumMin, kMediumDefault, knobScale);
        case Tier::small:  return lerpSize (kSmallMin, kSmallDefault, knobScale);
    }
    return lerpSize (kMediumMin, kMediumDefault, knobScale);
}

SpectralStretchEditor::Cell SpectralStretchEditor::buildControl (const juce::String& paramID)
{
    Cell cell;
    cell.id = paramID;
    cell.tier = UiControlSpec::tierFor (paramID);

    auto* param = processor.apvts.getParameter (paramID);
    jassert (param != nullptr);
    if (param == nullptr)
        return cell;

    const auto tooltip = SpectralStretchAudioProcessor::getParameterTooltip (paramID);

    if (paramID != "enabled")
    {
        // Name label above the control (the Enabled toggle in the header
        // carries its own text instead).
        cell.name = nameLabels.add (new juce::Label());
        cell.name->setText (UiControlSpec::shortName (paramID), juce::dontSendNotification);
        cell.name->setFont (juce::Font (juce::FontOptions (11.0f)));
        cell.name->setColour (juce::Label::textColourId, UiTheme::text);
        cell.name->setJustificationType (juce::Justification::centred);
        cell.name->setTooltip (tooltip);
        addAndMakeVisible (*cell.name);
    }

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
    {
        auto* combo = combos.add (new juce::ComboBox());
        combo->setComponentID (paramID);
        combo->setTooltip (tooltip);
        combo->addItemList (choice->choices, 1);
        combo->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (*combo);
        comboAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
            processor.apvts, paramID, *combo));
        cell.control = combo;
    }
    else if (dynamic_cast<juce::AudioParameterBool*> (param) != nullptr)
    {
        auto* toggle = toggles.add (new juce::ToggleButton());
        toggle->setComponentID (paramID);
        toggle->setTooltip (tooltip);
        toggle->setButtonText (UiControlSpec::shortName (paramID));
        addAndMakeVisible (*toggle);
        buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            processor.apvts, paramID, *toggle));
        cell.control = toggle;
    }
    else
    {
        auto* slider = sliders.add (new juce::Slider());
        slider->setComponentID (paramID);
        slider->setTooltip (tooltip);
        slider->setSliderStyle (juce::Slider::RotaryVerticalDrag);
        slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider->setPopupDisplayEnabled (false, false, nullptr);

        // (task 20) Normal accents are magenta, the small/niche tier is white,
        // and the heroes are a white disc + black marker + magenta arc (no
        // ring). `arcFrom` is the meaningful floor, `noArc` removes Seed's arc.
        const bool isSmall = cell.tier == Tier::small;
        const bool isHero  = cell.tier == Tier::hero;
        slider->setColour (juce::Slider::rotarySliderFillColourId,
                           isSmall ? UiTheme::accentWhite : UiTheme::accent);
        slider->getProperties().set ("accent", isSmall ? "white" : "magenta");
        slider->getProperties().set ("tier", UiControlSpec::tierName (cell.tier));
        slider->getProperties().set ("arcFrom", UiControlSpec::arcFrom (paramID));
        if (! UiControlSpec::hasArc (paramID))
            slider->getProperties().set ("noArc", true);
        if (isHero)
            slider->getProperties().set ("heroStyle", true);

        addAndMakeVisible (*slider);
        sliderAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            processor.apvts, paramID, *slider));
        cell.control = slider;

        cell.value = valueLabels.add (new juce::Label());
        cell.value->setFont (juce::Font (juce::FontOptions (10.0f)));
        cell.value->setColour (juce::Label::textColourId, isSmall ? UiTheme::accentWhite : UiTheme::accent);
        cell.value->setJustificationType (juce::Justification::centred);
        cell.value->setTooltip (tooltip);
        addAndMakeVisible (*cell.value);
        valueBindings.emplace_back (paramID, cell.value);
    }

    return cell;
}

void SpectralStretchEditor::buildLayout()
{
    // (task 20) Four heroes in one prominent row; the remaining controls in
    // a compact two-row grid. Large dials sit on alternating columns of row 1
    // so the 800x450 minimum (large 68 px in a ~65 px column) never overlaps a
    // neighbour. Row 2 holds the medium Clone and the small/niche dials.
    for (const char* id : { "speed", "refractor", "cutoff", "blurAmount" })
        heroRow.push_back (buildControl (id));

    for (const char* id : { "pitch", "phaseDecorrelation", "formantSemis", "spectralTilt",
                            "residual", "balance", "release", "sineLimiterThreshold",
                            "mix", "gain" })
        gridRow1.push_back (buildControl (id));

    for (const char* id : { "cloneAmount", "cloneShift", "cloneSpread", "pluckAmount",
                            "combSweep", "combNotches", "combRate", "blurWidth",
                            "blurTension", "seed" })
        gridRow2.push_back (buildControl (id));

    for (const char* id : { "bankSize", "fftSize", "interpolationMode", "pluckCurve" })
        comboColumn.push_back (buildControl (id));

    auto enabledCell = buildControl ("enabled");
    enabledToggle = dynamic_cast<juce::ToggleButton*> (enabledCell.control);
}

void SpectralStretchEditor::layoutCell (Cell& cell, juce::Rectangle<int> r)
{
    if (auto* slider = dynamic_cast<juce::Slider*> (cell.control))
    {
        const int knob = knobSizeFor (cell.tier);
        const int contentH = kNameHeight + knob + kValueHeight;
        const int y = r.getY() + juce::jmax (0, (r.getHeight() - contentH) / 2);

        if (cell.name != nullptr)
            cell.name->setBounds (r.getX() + 1, y, juce::jmax (1, r.getWidth() - 2), kNameHeight);

        slider->setBounds (r.getCentreX() - knob / 2, y + kNameHeight, knob, knob);

        if (cell.value != nullptr)
            cell.value->setBounds (r.getX() + 1, y + kNameHeight + knob,
                                   juce::jmax (1, r.getWidth() - 2), kValueHeight);
    }
    else if (cell.control != nullptr)
    {
        const int controlWidth = juce::jmax (20, r.getWidth() - 12);
        const int comboHeight = juce::jlimit (16, kComboMax,
                                              r.getHeight() - kNameHeight - 2);
        const int contentH = kNameHeight + comboHeight;
        const int y = r.getY() + juce::jmax (0, (r.getHeight() - contentH) / 2);

        if (cell.name != nullptr)
            cell.name->setBounds (r.getX() + 1, y, juce::jmax (1, r.getWidth() - 2), kNameHeight);

        cell.control->setBounds (r.getCentreX() - controlWidth / 2,
                                 y + kNameHeight, controlWidth, comboHeight);
    }
}

int SpectralStretchEditor::cellHeightFor (const Cell& cell) const
{
    if (dynamic_cast<juce::Slider*> (cell.control) != nullptr)
        return kNameHeight + knobSizeFor (cell.tier) + kValueHeight;

    if (dynamic_cast<juce::ToggleButton*> (cell.control) != nullptr)
        return 24;

    const int comboHeight = juce::jlimit (16, kComboMax, 22);
    return kNameHeight + comboHeight;
}

int SpectralStretchEditor::rowHeightFor (const std::vector<Cell>& row) const
{
    int h = 0;
    for (const auto& c : row)
        h = juce::jmax (h, cellHeightFor (c));
    return h;
}

void SpectralStretchEditor::resized()
{
    auto area = getLocalBounds().reduced (kPad);

    // Narrow RIGHT spectrograph strip: 15 % of the editor width and the
    // full (>= 90 %) height of the content area.
    const int spectroWidth = juce::jlimit (100, juce::jmax (100, area.getWidth() / 2),
                                           juce::roundToInt (getWidth() * 0.15f));
    auto spectroArea = area.removeFromRight (spectroWidth);
    spectrograph.setBounds (spectroArea);
    area.removeFromRight (kGap);

    // Header: name, Enabled toggle, live engine status.
    auto header = area.removeFromTop (kHeaderHeight);
    titleLabel.setBounds (header.removeFromLeft (juce::jmin (240, header.getWidth() / 2)));
    if (enabledToggle != nullptr)
    {
        const int toggleW = juce::jmin (110, header.getWidth() / 3);
        auto toggleArea = header.removeFromLeft (toggleW);
        enabledToggle->setBounds (toggleArea.getX() + 2,
                                  toggleArea.getY() + (kHeaderHeight - 22) / 2,
                                  toggleArea.getWidth() - 4, 22);
    }
    statusLabel.setBounds (header);

    // Waveform: 22 % of the editor height, full width of the left region.
    const int waveformHeight = juce::jmax (64, juce::roundToInt (getHeight() * 0.22f));
    waveform.setBounds (area.removeFromTop (waveformHeight));
    area.removeFromTop (kGap);

    controlsArea = area;
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return;

    // Tier scale: 0 at the 800x450 minimum, 1 at the 1120x640 default. The
    // width term keeps the hierarchy safe at tall-but-narrow windows too.
    const float heightT = juce::jlimit (0.0f, 1.0f, (float) (getHeight() - 450) / 190.0f);
    const float widthT  = juce::jlimit (0.0f, 1.0f, ((float) area.getWidth() - 656.0f) / 272.0f);
    knobScale = juce::jmin (heightT, widthT);

    // Hero block: four heroes in a row, Engine/Pluck combos stacked at the
    // right of the same block.
    const int heroKnob = knobSizeFor (Tier::hero);
    const int heroCellH = kNameHeight + heroKnob + kValueHeight;
    auto heroBlock = area.removeFromTop (heroCellH);
    heroBlockBounds = heroBlock;

    const int comboW = juce::jlimit (150, 300, juce::roundToInt (heroBlock.getWidth() * 0.28f));
    auto comboArea = heroBlock.removeFromRight (comboW);
    heroBlock.removeFromRight (kGap);

    const int heroCellW = heroBlock.getWidth() / juce::jmax (1, (int) heroRow.size());
    for (size_t i = 0; i < heroRow.size(); ++i)
        layoutCell (heroRow[i], { heroBlock.getX() + (int) i * heroCellW, heroBlock.getY(),
                                  heroCellW, heroCellH });

    const int comboSlot = comboArea.getHeight() / juce::jmax (1, (int) comboColumn.size());
    for (size_t i = 0; i < comboColumn.size(); ++i)
        layoutCell (comboColumn[i], { comboArea.getX(), comboArea.getY() + (int) i * comboSlot,
                                      comboArea.getWidth(), comboSlot });

    area.removeFromTop (kGap);

    // Compact two-row control grid. Leftover height is shared evenly, so
    // there is no dead strip at the bottom of the columns.
    const int row1H = rowHeightFor (gridRow1);
    const int row2H = rowHeightFor (gridRow2);
    const int spare = juce::jmax (0, area.getHeight() - row1H - row2H - kGap);

    auto row1 = area.removeFromTop (row1H + spare / 2);
    area.removeFromTop (kGap);
    auto row2 = area.removeFromTop (row2H + (spare - spare / 2));

    columnWidth = area.getWidth() / kGridColumns;
    if (columnWidth <= 0)
        return;

    // Narrow minimum-window columns get the compact display name.
    const bool compactNames = columnWidth < 78;
    const auto relabel = [compactNames] (std::vector<Cell>& row)
    {
        for (auto& c : row)
            if (c.name != nullptr)
                c.name->setText (compactNames ? UiControlSpec::compactName (c.id)
                                                       : UiControlSpec::shortName (c.id),
                                 juce::dontSendNotification);
    };
    relabel (gridRow1);
    relabel (gridRow2);

    const auto layoutRow = [this] (std::vector<Cell>& row, juce::Rectangle<int> r)
    {
        for (size_t c = 0; c < row.size(); ++c)
        {
            const int x = r.getX() + (int) c * columnWidth;
            const int w = (int) c == (int) row.size() - 1 ? (r.getRight() - x) : columnWidth;
            layoutCell (row[c], { x, r.getY(), w, r.getHeight() });
        }
    };

    layoutRow (gridRow1, row1);
    layoutRow (gridRow2, row2);
}

void SpectralStretchEditor::updateReadouts()
{
    const int fft = processor.getAppliedFFTSize();
    const int hop = processor.getEngineHop();
    const int lat = processor.getEngineLatencySamples();
    juce::String s;
    s << "FFT " << (fft > 0 ? juce::String (fft) : juce::String ("-"))
      << "   HOP " << (hop > 0 ? juce::String (hop) : juce::String ("-"))
      << "   LATENCY " << (lat > 0 ? juce::String (lat) : juce::String ("-"));
    statusLabel.setText (s, juce::dontSendNotification);

    for (auto& binding : valueBindings)
        if (binding.second != nullptr)
            if (auto* param = processor.apvts.getParameter (binding.first))
                binding.second->setText (param->getCurrentValueAsText(),
                                         juce::dontSendNotification);
}

void SpectralStretchEditor::timerCallback()
{
    updateReadouts();
}

void SpectralStretchEditor::paint (juce::Graphics& g)
{
    g.fillAll (UiTheme::bg);

    // (task 20) A subtle panel behind the hero row makes the four heroes
    // read as one prominent block without the old hero ring.
    if (! heroBlockBounds.isEmpty())
    {
        g.setColour (UiTheme::panel.withAlpha (0.45f));
        g.fillRect (heroBlockBounds);
        g.setColour (UiTheme::line);
        g.drawRect (heroBlockBounds, 1);
    }
}
