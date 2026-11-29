#include "UiEditor.h"
#include "PluginProcessor.h"

namespace
{
    constexpr int kGridColumns = 7;
    constexpr int kMaxHeadersPerColumn = 2;
    constexpr int kMaxCellsPerColumn = 5;
    constexpr int kHeaderHeight = 10;
    constexpr int kNameHeight = 11;
    constexpr int kValueHeight = 11;
    constexpr int kMinKnob = 56;
    constexpr int kMaxKnob = 64;
}

SpectralStretchEditor::SpectralStretchEditor (SpectralStretchAudioProcessor& p)
    : juce::AudioProcessorEditor (&p), processor (p), waveform (p)
{
    setComponentID ("editor");
    setLookAndFeel (&lookAndFeel);
    setOpaque (true);
    setResizable (true, true);
    setResizeLimits (960, 540, 4096, 2400);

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

    setSize (1280, 720);
    updateReadouts();
    startTimerHz (20);
}

SpectralStretchEditor::~SpectralStretchEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

juce::String SpectralStretchEditor::shortName (const juce::String& id)
{
    if (id == "speed")               return "Speed";
    if (id == "pitch")               return "Pitch";
    if (id == "formantSemis")        return "Formant";
    if (id == "refractor")           return "Refractor";
    if (id == "release")             return "Release";
    if (id == "pluckAmount")         return "Pluck";
    if (id == "pluckCurve")          return "Pluck Curve";
    if (id == "residual")            return "Residual";
    if (id == "phaseDecorrelation")  return "Phase Decorrelation";
    if (id == "cloneAmount")         return "Clone";
    if (id == "cloneShift")          return "Clone Shift";
    if (id == "cloneSpread")         return "Clone Spread";
    if (id == "combSweep")           return "Comb Sweep";
    if (id == "combNotches")         return "Comb Notches";
    if (id == "combRate")            return "Comb Rate";
    if (id == "blurAmount")          return "Blur";
    if (id == "blurWidth")           return "Blur Width";
    if (id == "blurTension")         return "Blur Tension";
    if (id == "cutoff")              return "Cutoff";
    if (id == "balance")             return "Weak/Strong";
    if (id == "spectralTilt")        return "Spectral Tilt";
    if (id == "sineLimiterThreshold") return "Sine Limiter";
    if (id == "bankSize")            return "Bank Size";
    if (id == "fftSize")             return "FFT Size";
    if (id == "interpolationMode")   return "Interpolation";
    if (id == "seed")                return "Seed";
    if (id == "enabled")             return "Enabled";
    if (id == "mix")                 return "Mix";
    if (id == "gain")                return "Gain";
    return id;
}

SpectralStretchEditor::Cell SpectralStretchEditor::buildControl (const juce::String& paramID)
{
    Cell cell;
    auto* param = processor.apvts.getParameter (paramID);
    jassert (param != nullptr);
    if (param == nullptr)
        return cell;

    cell.name = nameLabels.add (new juce::Label());
    cell.name->setText (shortName (paramID), juce::dontSendNotification);
    cell.name->setFont (juce::Font (juce::FontOptions (11.0f)));
    cell.name->setColour (juce::Label::textColourId, UiTheme::text);
    cell.name->setJustificationType (juce::Justification::centred);
    addAndMakeVisible (*cell.name);

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
    {
        auto* combo = combos.add (new juce::ComboBox());
        combo->setComponentID (paramID);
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
        toggle->setButtonText ({});
        addAndMakeVisible (*toggle);
        buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            processor.apvts, paramID, *toggle));
        cell.control = toggle;
    }
    else
    {
        auto* slider = sliders.add (new juce::Slider());
        slider->setComponentID (paramID);
        slider->setSliderStyle (juce::Slider::RotaryVerticalDrag);
        slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider->setPopupDisplayEnabled (false, false, nullptr);
        addAndMakeVisible (*slider);
        sliderAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            processor.apvts, paramID, *slider));
        cell.control = slider;

        cell.value = valueLabels.add (new juce::Label());
        cell.value->setFont (juce::Font (juce::FontOptions (10.0f)));
        cell.value->setColour (juce::Label::textColourId, UiTheme::accent);
        cell.value->setJustificationType (juce::Justification::centred);
        addAndMakeVisible (*cell.value);
        valueBindings.emplace_back (paramID, cell.value);
    }
    return cell;
}

void SpectralStretchEditor::buildLayout()
{
    // Suggested grouping; order is left -> right, top -> bottom per column.
    const std::vector<std::vector<GroupSpec>> groups = {
        { { "MOTION",  { "speed", "pitch" } },
          { "OUTPUT",  { "enabled", "mix", "gain" } } },
        { { "TONAL",   { "formantSemis", "refractor", "release", "pluckAmount", "pluckCurve" } } },
        { { "TEXTURE", { "residual", "phaseDecorrelation" } },
          { "CLONE",   { "cloneAmount", "cloneShift", "cloneSpread" } } },
        { { "COMB",    { "combSweep", "combNotches", "combRate" } } },
        { { "BLUR",    { "blurAmount", "blurWidth", "blurTension" } } },
        { { "SPECTRAL",{ "cutoff", "balance", "spectralTilt", "sineLimiterThreshold" } } },
        { { "ENGINE",  { "bankSize", "fftSize", "interpolationMode", "seed" } } },
    };

    columns.resize (kGridColumns);
    for (size_t c = 0; c < groups.size() && (int) c < kGridColumns; ++c)
    {
        for (const auto& g : groups[c])
        {
            auto* header = headerLabels.add (new juce::Label());
            header->setText (g.title, juce::dontSendNotification);
            header->setFont (juce::Font (juce::FontOptions (9.0f)).boldened());
            header->setColour (juce::Label::textColourId, UiTheme::muted);
            header->setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (*header);

            Item h;
            h.header = true;
            h.headerLabel = header;
            columns[c].push_back (h);

            for (const auto& id : g.ids)
            {
                Item item;
                item.cell = buildControl (id);
                columns[c].push_back (item);
            }
        }
    }
}

void SpectralStretchEditor::layoutCell (Cell& cell, juce::Rectangle<int> r)
{
    if (cell.name != nullptr)
        cell.name->setBounds (r.getX() + 1, r.getY(), r.getWidth() - 2, kNameHeight);

    const int knob = juce::jlimit (kMinKnob, kMaxKnob,
                                   r.getHeight() - kNameHeight - kValueHeight - 2);
    const int contentHeight = kNameHeight + knob + kValueHeight;
    const int top = r.getY() + juce::jmax (0, (r.getHeight() - contentHeight) / 2);

    if (cell.value != nullptr)
        cell.value->setBounds (r.getX() + 1, top + kNameHeight + knob,
                               r.getWidth() - 2, kValueHeight);

    if (auto* slider = dynamic_cast<juce::Slider*> (cell.control))
    {
        slider->setBounds (r.getCentreX() - knob / 2, top + kNameHeight, knob, knob);
    }
    else if (cell.control != nullptr)
    {
        const int controlHeight = 24;
        const int controlWidth = juce::jmax (20, r.getWidth() - 12);
        cell.control->setBounds (r.getCentreX() - controlWidth / 2,
                                 top + kNameHeight + (knob - controlHeight) / 2,
                                 controlWidth, controlHeight);
    }
}

void SpectralStretchEditor::resized()
{
    auto area = getLocalBounds().reduced (8);

    // Narrow RIGHT spectrograph strip: ~15 % of the editor width and the
    // full (>= 90 %) height of the content area.
    const int spectroWidth = juce::jlimit (100, juce::jmax (100, area.getWidth() / 3),
                                           juce::roundToInt (getWidth() * 0.15f));
    auto spectroArea = area.removeFromRight (spectroWidth);
    spectrograph.setBounds (spectroArea);
    area.removeFromRight (8);

    auto header = area.removeFromTop (28);
    titleLabel.setBounds (header.removeFromLeft (juce::jmin (320, header.getWidth() / 2)));
    statusLabel.setBounds (header);

    const int waveformHeight = juce::jlimit (56, 140,
                                             juce::roundToInt (getHeight() * 0.14f));
    waveform.setBounds (area.removeFromTop (waveformHeight));
    area.removeFromTop (6);

    controlsArea = area;
    const int cols = (int) columns.size();
    if (cols <= 0 || area.getWidth() <= 0 || area.getHeight() <= 0)
        return;

    columnWidth = area.getWidth() / cols;
    cellHeight = juce::jmax (60, (area.getHeight() - kMaxHeadersPerColumn * kHeaderHeight)
                                    / kMaxCellsPerColumn);

    for (int c = 0; c < cols; ++c)
    {
        const int x = area.getX() + c * columnWidth;
        const int w = (c == cols - 1) ? (area.getRight() - x) : columnWidth;
        int y = area.getY();
        for (auto& item : columns[(size_t) c])
        {
            if (item.header)
            {
                item.headerLabel->setBounds (x + 3, y, juce::jmax (1, w - 6), kHeaderHeight);
                y += kHeaderHeight;
            }
            else
            {
                layoutCell (item.cell, juce::Rectangle<int> (x, y, w, cellHeight));
                y += cellHeight;
            }
        }
    }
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
}
