#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"

// Dark theme + embedded italic typeface (Poppins Italic, SIL Open Font License).
class RogerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RogerLookAndFeel()
    {
        regular = juce::Typeface::createSystemTypefaceFor (BinaryData::PoppinsItalic_ttf,
                                                           (size_t) BinaryData::PoppinsItalic_ttfSize);
        semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::PoppinsSemiBoldItalic_ttf,
                                                            (size_t) BinaryData::PoppinsSemiBoldItalic_ttfSize);

        setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff1a222b));
        setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff2c3640));
        setColour (juce::ComboBox::textColourId, juce::Colours::white);
        setColour (juce::ComboBox::arrowColourId, juce::Colour (0xff8c99a6));
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1a222b));
        setColour (juce::PopupMenu::textColourId, juce::Colours::white);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff2a6f97));
        setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1a222b));
        setColour (juce::TextButton::textColourOffId, juce::Colour (0xffc7d0d9));
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0151b22));
        setColour (juce::TooltipWindow::textColourId, juce::Colours::white);
        setColour (juce::TooltipWindow::outlineColourId, juce::Colour (0xff2c3640));
    }

    // All text sizes are given at 100% and multiplied by the user's text-size setting.
    void setScale (float newScale) { scale = newScale; }
    float getScale() const { return scale; }

    juce::Font font (float height, bool semiBold = false) const
    {
        return juce::Font (juce::FontOptions (semiBold ? semibold : regular).withHeight (height * scale));
    }

    juce::Font getLabelFont (juce::Label&) override { return font (14.0f); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return font (15.0f); }
    juce::Font getPopupMenuFont() override { return font (16.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font (15.0f, true); }

    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override
    {
        const auto layout = makeTipLayout (tipText, 400.0f);
        const int w = (int) (layout.getWidth() + 18.0f);
        const int h = (int) (layout.getHeight() + 12.0f);

        return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                     screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6,
                                     w, h)
            .constrainedWithin (parentArea);
    }

    void drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        auto bounds = juce::Rectangle<float> ((float) width, (float) height);
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
        g.fillRoundedRectangle (bounds, 5.0f);
        g.setColour (findColour (juce::TooltipWindow::outlineColourId));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 5.0f, 1.0f);

        makeTipLayout (text, 400.0f).draw (g, bounds.reduced (9.0f, 6.0f));
    }

private:
    juce::TextLayout makeTipLayout (const juce::String& text, float maxWidth) const
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::centredLeft);
        s.append (text, font (14.0f), findColour (juce::TooltipWindow::textColourId));

        juce::TextLayout layout;
        layout.createLayoutWithBalancedLineLengths (s, maxWidth);
        return layout;
    }

    juce::Typeface::Ptr regular, semibold;
    float scale = 1.0f;
};
