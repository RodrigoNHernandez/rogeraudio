#pragma once

#include "PluginProcessor.h"
#include "RogerLookAndFeel.h"

class RogerEditor : public juce::AudioProcessorEditor,
                    private juce::Timer
{
public:
    explicit RogerEditor (RogerProcessor&);
    ~RogerEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    void timerCallback() override;
    void addSlider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& tip,
                    const juce::String& paramId, std::unique_ptr<SliderAttachment>& att);
    void addCombo (juce::ComboBox& c, juce::Label& l, const juce::String& text, const juce::String& tip,
                   const juce::String& paramId, std::unique_ptr<ComboAttachment>& att);

    // Zoom helpers (frequency axis, log10 of Hz)
    void setView (float anchorLog, float anchorFrac, float newSpan);
    void resetView();

    RogerLookAndFeel laf; // declared first so it is destroyed last
    RogerProcessor& proc;

    juce::TooltipWindow tooltipWindow { this, 500 };

    juce::Slider slopeSlider, sensSlider, fallSlider;
    juce::ComboBox smoothBox, rangeBox;
    juce::Label slopeLabel, sensLabel, fallLabel, smoothLabel, rangeLabel;
    std::unique_ptr<SliderAttachment> slopeAtt, sensAtt, fallAtt;
    std::unique_ptr<ComboAttachment> smoothAtt, rangeAtt;
    juce::TextButton zonesButton { "Overlaps" };

    bool showZones = false;

    juce::Rectangle<float> graphArea, panelArea;
    juce::Rectangle<int> brandArea, headerArea;
    juce::Point<float> hoverPos { -1.0f, -1.0f };
    double lastTick = 0.0;

    std::array<float, SpectrumEngine::numPoints> logFreqs {};

    // visible frequency window (log10 Hz) and drag state
    float viewLo = 0.0f, viewHi = 0.0f;
    bool dragging = false;
    float dragStartY = 0.0f, dragAnchorLog = 0.0f, dragAnchorFrac = 0.0f, dragStartSpan = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RogerEditor)
};
