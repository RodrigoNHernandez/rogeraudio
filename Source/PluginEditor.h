#pragma once

#include "PluginProcessor.h"

class OverlapScopeEditor : public juce::AudioProcessorEditor,
                           private juce::Timer
{
public:
    explicit OverlapScopeEditor (OverlapScopeProcessor&);
    ~OverlapScopeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    void timerCallback() override;
    void addSlider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& paramId,
                    std::unique_ptr<SliderAttachment>& att);
    void addCombo (juce::ComboBox& c, juce::Label& l, const juce::String& text, const juce::String& paramId,
                   const juce::StringArray& items, std::unique_ptr<ComboAttachment>& att);

    OverlapScopeProcessor& proc;

    juce::Slider slopeSlider, sensSlider, fallSlider;
    juce::ComboBox smoothBox, rangeBox;
    juce::Label slopeLabel, sensLabel, fallLabel, smoothLabel, rangeLabel;
    std::unique_ptr<SliderAttachment> slopeAtt, sensAtt, fallAtt;
    std::unique_ptr<ComboAttachment> smoothAtt, rangeAtt;

    juce::Rectangle<float> graphArea, panelArea;
    juce::Point<float> hoverPos { -1.0f, -1.0f };
    double lastTick = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OverlapScopeEditor)
};
