#include "UiSpectrograph.h"
#include "UiLookAndFeel.h"

UiSpectrograph::UiSpectrograph()
{
    setComponentID ("spectrograph");
    setOpaque (true);
}

void UiSpectrograph::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds();

    g.setColour (UiTheme::panel);
    g.fillRect (r);
    g.setColour (UiTheme::line);
    g.drawRect (r, 1);

    // Placeholder grid: horizontal third-octave-style divisions.
    g.setColour (UiTheme::line);
    for (int i = 1; i < 6; ++i)
    {
        const int y = r.getY() + r.getHeight() * i / 6;
        g.drawHorizontalLine (y, (float) r.getX() + 5.0f, (float) r.getRight() - 5.0f);
    }

    g.setColour (UiTheme::muted);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("SPECTRUM", r.reduced (6, 4), juce::Justification::topLeft, false);
    g.drawText ("TASK 20", r.reduced (6, 4), juce::Justification::bottomLeft, false);
}
