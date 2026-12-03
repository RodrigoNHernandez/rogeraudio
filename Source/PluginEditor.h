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

    // size in pixels of a layout measure given at 100% text size
    int px (float v) const { return (int) std::round (v * laf.getScale()); }

    // zoom (frequency axis, log10 of Hz)
    void setView (float anchorLog, float anchorFrac, float newSpan);
    void resetView();
    float logFromX (float x) const;

    // frequency solo
    void updateSolo();

    // settings menu (saved for all instances in a small settings file)
    void showSettingsMenu();
    void handleSettingsResult (int result);
    void loadSettings();
    void saveSettings() const;
    void applyTextScale();

    // reference comparison
    void chooseReferenceFile();
    void layoutReferencePanel();
    void paintReferencePanel (juce::Graphics& g);
    void computeOffsets (float& mixOffset, float& refOffset) const;
    bool buildRefArrays (SpectrumEngine::Curve& mix, SpectrumEngine::Curve& ref) const;

    RogerLookAndFeel laf; // declared first so it is destroyed last
    RogerProcessor& proc;

    juce::TooltipWindow tooltipWindow { this, 500 };

    juce::Slider slopeSlider, sensSlider, fallSlider;
    juce::ComboBox smoothBox, rangeBox, channelBox;
    juce::Label slopeLabel, sensLabel, fallLabel, smoothLabel, rangeLabel, channelLabel;
    std::unique_ptr<SliderAttachment> slopeAtt, sensAtt, fallAtt;
    std::unique_ptr<ComboAttachment> smoothAtt, rangeAtt, channelAtt;
    juce::TextButton zonesButton { "Overlaps" };
    juce::TextButton settingsButton { "Settings" };
    juce::TextButton modeLiveButton { "Live" }, modeAvgButton { "Average" };
    juce::TextButton resetAvgButton { "Reset" }, snapButton { "Snapshot" }, referenceButton { "Reference" };

    // reference panel
    juce::TextButton loadRefButton { "Load..." }, clearRefButton { "Clear" }, matchButton { "Match" };
    juce::ComboBox matchModeBox;
    juce::Slider refGainSlider;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> refInfoArea, refBandsArea;
    bool referenceMode = false;
    int matchMode = 0;

    MultiSnapshot snap; // latest data from the analysis thread (one entry per sidechain source)
    bool averageMode = false;
    bool showPeaks = true;

    bool showZones = false;

    juce::Rectangle<float> graphArea, panelArea;
    juce::Rectangle<int> brandArea, headerArea, legendArea;
    juce::Point<float> hoverPos { -1.0f, -1.0f };

    std::array<float, SpectrumEngine::numPoints> logFreqs {};

    // visible frequency window (log10 Hz) and zoom-drag state
    float viewLo = 0.0f, viewHi = 0.0f;
    bool dragging = false;
    float dragStartY = 0.0f, dragAnchorLog = 0.0f, dragAnchorFrac = 0.0f, dragStartSpan = 0.0f;

    // frequency solo state (Shift + click and hold on the graph)
    bool soloing = false;
    float soloLog = 3.0f;

    // settings
    int textScalePercent = 130;
    int soloSourceIndex = 0;
    int soloBwIndex = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RogerEditor)
};
