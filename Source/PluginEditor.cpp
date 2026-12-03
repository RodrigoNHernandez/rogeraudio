#include "PluginEditor.h"

#include <initializer_list>

#include "NoteName.h"

namespace
{
const juce::Colour bgColour { 0xff0f1318 };
const juce::Colour gridColour { 0xff232b33 };
const juce::Colour textColour { 0xff8c99a6 };
const juce::Colour mainColour { 0xff4fc3f7 };  // this track
const juce::Colour sideColour { 0xffe040fb };  // sidechain track 1
const juce::Colour sourceColours[kNumSources] = { juce::Colour (0xffe040fb), juce::Colour (0xffffb74d),
                                                  juce::Colour (0xffaed581), juce::Colour (0xffffee58) };

const juce::Colour refColour { 0xfff5d76e };   // reference curve

const float fullLo = std::log10 (SpectrumEngine::minFreq);
const float fullHi = std::log10 (SpectrumEngine::maxFreq);
constexpr float minSpan = 0.12f; // smallest visible window, in decades

constexpr int textScalePresets[] = { 100, 115, 130, 150, 175 };
const char* const textScaleNames[] = { "Small (100%)", "Medium (115%)", "Large (130%)",
                                       "Extra large (150%)", "Huge (175%)" };
constexpr float soloBwTable[] = { 1.0f / 6.0f, 1.0f / 3.0f, 2.0f / 3.0f };
const char* const soloBwNames[] = { "Narrow (1/6 octave)", "Medium (1/3 octave)", "Wide (2/3 octave)" };

juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Roger";
    o.folderName = "Roher Audio";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    o.storageFormat = juce::PropertiesFile::storeAsXML;
    return o;
}

juce::Colour heat (float s)
{
    s = juce::jlimit (0.0f, 1.0f, s);
    const juce::Colour lo { 0xff3b6ea5 }, mid { 0xfff2a900 }, hi { 0xffe5202a };
    const auto c = s < 0.5f ? lo.interpolatedWith (mid, s / 0.5f)
                            : mid.interpolatedWith (hi, (s - 0.5f) / 0.5f);
    return c.withAlpha (0.15f + 0.65f * s);
}

// same colour ramp, but fully transparent where there is no collision
juce::Colour heatFade (float s, float alphaScale)
{
    if (s < 0.03f)
        return heat (0.0f).withAlpha (0.0f);

    return heat (s).withMultipliedAlpha (alphaScale);
}

juce::String formatFreq (float f)
{
    if (f < 1000.0f)
        return juce::String ((int) std::round (f)) + " Hz";

    return juce::String (f / 1000.0f, 1) + " kHz";
}

juce::String tickLabel (float f)
{
    if (f < 1000.0f)
        return juce::String ((int) std::round (f));

    auto t = juce::String (f / 1000.0f, 2);
    while (t.endsWith ("0"))
        t = t.dropLastCharacters (1);
    if (t.endsWith ("."))
        t = t.dropLastCharacters (1);
    return t + "k";
}

juce::String formatPeakFreq (float f)
{
    if (f < 1000.0f)
        return juce::String (f, 1) + " Hz";

    return juce::String (f / 1000.0f, 2) + " kHz";
}

juce::String formatDuration (float seconds)
{
    const int s = (int) std::round (seconds);
    if (s < 60)
        return juce::String (s) + " s";

    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2) + " min";
}

float rangeDbFromIndex (int idx)
{
    static constexpr float table[] = { 60.0f, 90.0f, 120.0f };
    return table[juce::jlimit (0, 2, idx)];
}

float textWidth (const juce::Font& f, const juce::String& s)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, s, 0.0f, 0.0f);
    return ga.getBoundingBox (0, -1, true).getWidth();
}

// first option that fits in maxW (empty string if none fits)
juce::String fitText (const juce::Font& f, float maxW, std::initializer_list<juce::String> options)
{
    for (const auto& o : options)
        if (textWidth (f, o) <= maxW)
            return o;

    return {};
}

// Catmull-Rom interpolation of a display curve at a fractional index
float cubicAt (const std::array<float, SpectrumEngine::numPoints>& a, float fi)
{
    constexpr int n = SpectrumEngine::numPoints;
    fi = juce::jlimit (0.0f, (float) (n - 1), fi);
    const int i = juce::jmin ((int) fi, n - 2);
    const float t = fi - (float) i;
    const float p0 = a[(size_t) juce::jmax (i - 1, 0)];
    const float p1 = a[(size_t) i];
    const float p2 = a[(size_t) (i + 1)];
    const float p3 = a[(size_t) juce::jmin (i + 2, n - 1)];
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t
                   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
}

float linearAt (const std::array<float, SpectrumEngine::numPoints>& a, float fi)
{
    constexpr int n = SpectrumEngine::numPoints;
    fi = juce::jlimit (0.0f, (float) (n - 1), fi);
    const int i = juce::jmin ((int) fi, n - 2);
    const float t = fi - (float) i;
    return a[(size_t) i] * (1.0f - t) + a[(size_t) (i + 1)] * t;
}

// ---- reference comparison helpers: difference between the mix and the reference (mix - reference)
constexpr float toleranceDb = 3.0f;

float pointFrequency (int i)
{
    return SpectrumEngine::minFreq * std::pow (SpectrumEngine::maxFreq / SpectrumEngine::minFreq,
                                               (float) i / (float) (SpectrumEngine::numPoints - 1));
}

// smoothed difference per display point; valid[i] is false where either curve has no data
void computeDiff (const SpectrumEngine::Curve& mix, const SpectrumEngine::Curve& ref,
                  std::array<float, SpectrumEngine::numPoints>& d, std::array<bool, SpectrumEngine::numPoints>& valid)
{
    constexpr int N = SpectrumEngine::numPoints;
    constexpr int w = 6;

    for (int i = 0; i < N; ++i)
    {
        float sum = 0.0f;
        int count = 0;
        for (int j = juce::jmax (0, i - w); j <= juce::jmin (N - 1, i + w); ++j)
            if (mix[(size_t) j] > -140.0f && ref[(size_t) j] > -140.0f)
            {
                sum += mix[(size_t) j] - ref[(size_t) j];
                ++count;
            }

        valid[(size_t) i] = count > w;
        d[(size_t) i] = count > 0 ? sum / (float) count : 0.0f;
    }
}

struct DiffZone
{
    float fLo = 0, fHi = 0, mean = 0, score = 0;
};

std::vector<DiffZone> findDiffZones (const std::array<float, SpectrumEngine::numPoints>& d,
                                     const std::array<bool, SpectrumEngine::numPoints>& valid)
{
    constexpr int N = SpectrumEngine::numPoints;
    std::vector<DiffZone> zones;
    int i = 0;

    while (i < N)
    {
        if (! valid[(size_t) i] || std::abs (d[(size_t) i]) < toleranceDb)
        {
            ++i;
            continue;
        }

        const bool positive = d[(size_t) i] > 0.0f;
        int j = i;
        double sum = 0.0, score = 0.0;
        while (j < N && valid[(size_t) j] && std::abs (d[(size_t) j]) >= toleranceDb && (d[(size_t) j] > 0.0f) == positive)
        {
            sum += (double) d[(size_t) j];
            score += (double) (std::abs (d[(size_t) j]) - toleranceDb);
            ++j;
        }

        if (j - i >= 30) // at least about 1/6 octave
        {
            DiffZone z;
            z.fLo = pointFrequency (i);
            z.fHi = pointFrequency (j - 1);
            z.mean = (float) (sum / (double) (j - i));
            z.score = (float) score;
            zones.push_back (z);
        }

        i = j;
    }

    std::sort (zones.begin(), zones.end(), [] (const DiffZone& a, const DiffZone& b) { return a.score > b.score; });
    if (zones.size() > 5)
        zones.resize (5);
    return zones;
}
} // namespace

//==============================================================================
RogerEditor::RogerEditor (RogerProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&laf);
    loadSettings();

    for (int i = 0; i < SpectrumEngine::numPoints; ++i)
        logFreqs[(size_t) i] = fullLo + (fullHi - fullLo) * (float) i / (float) (SpectrumEngine::numPoints - 1);

    resetView();

    addSlider (slopeSlider, slopeLabel, "Slope",
               "Tilts the display in dB per octave so that normal music looks flat. 0 = flat analyzer, "
               "4.5 = SPAN-style. It also affects how collisions are measured.",
               "slope", slopeAtt);
    addCombo (smoothBox, smoothLabel, "Smoothing",
              "Averages neighbouring frequencies into 1/N-octave bands. 1/3 and 1/2: smooth and readable. "
              "1/24 or Off: more detail but jagged. Wider smoothing merges narrow peaks into broader zones.",
              "smooth", smoothAtt);
    addCombo (rangeBox, rangeLabel, "Range",
              "Visible level range of the graph (60, 90 or 120 dB below 0 dBFS). Display only: "
              "it does not change the collision detection.",
              "range", rangeAtt);
    addSlider (sensSlider, sensLabel, "Sensitivity",
               "How far below the quieter track's peak an overlap still counts as a collision. "
               "Low (10-20 dB): only the loudest overlaps are flagged. High (40-60 dB): quieter overlaps are flagged too.",
               "sens", sensAtt);
    addSlider (fallSlider, fallLabel, "Decay",
               "How fast the curves fall after a peak, in dB per second. Low = peaks stay visible longer.",
               "fall", fallAtt);
    addCombo (channelBox, channelLabel, "Channel",
              "Which part of the stereo signal is analysed. Mid (L+R) is what both channels share and is the same as mono; "
              "Side (L-R) is what differs between left and right. Use Side to find overlaps in the stereo width.",
              "channel", channelAtt);

    zonesButton.setClickingTogglesState (true);
    zonesButton.setColour (juce::TextButton::buttonOnColourId, mainColour.darker (0.5f));
    zonesButton.setTooltip ("Show or hide the ranked list of overlapping frequency zones.");
    zonesButton.onClick = [this]
    {
        showZones = zonesButton.getToggleState();
        resized();
        repaint();
    };
    addAndMakeVisible (zonesButton);

    auto styleToggle = [] (juce::TextButton& b)
    {
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonOnColourId, mainColour.darker (0.5f));
    };

    styleToggle (modeLiveButton);
    styleToggle (modeAvgButton);
    styleToggle (snapButton);
    modeLiveButton.setRadioGroupId (1001);
    modeAvgButton.setRadioGroupId (1001);
    modeLiveButton.setToggleState (true, juce::dontSendNotification);

    modeLiveButton.setTooltip ("Show what is playing right now.");
    modeAvgButton.setTooltip ("Show the long-term average of the whole section. Only the moments when both tracks sound "
                              "are counted, so collisions that repeat over time stand out.");
    resetAvgButton.setTooltip ("Clear the long-term average and start again.");
    snapButton.setTooltip ("Capture the current curves and keep them on screen as dashed lines, to compare before and "
                           "after a change. Click again to remove them.");

    modeLiveButton.onClick = [this] { averageMode = false; repaint(); };
    modeAvgButton.onClick = [this] { averageMode = true; repaint(); };
    resetAvgButton.onClick = [this] { proc.resetAverage(); };
    snapButton.onClick = [this]
    {
        if (snapButton.getToggleState())
            proc.captureSnapshot (averageMode);
        else
            proc.clearSnapshot();
    };

    for (auto* b : { &modeLiveButton, &modeAvgButton, &resetAvgButton, &snapButton })
        addAndMakeVisible (*b);

    snapButton.setToggleState (proc.hasSnapshot(), juce::dontSendNotification);

    // ---- reference comparison (mix against a reference song)
    referenceButton.setClickingTogglesState (true);
    referenceButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff9a6b2a));
    referenceButton.setTooltip ("Compare this track with a reference song: tonal balance difference, level-matched by loudness (LUFS).");
    referenceButton.onClick = [this]
    {
        referenceMode = referenceButton.getToggleState();
        zonesButton.setEnabled (! referenceMode);
        resized();
        repaint();
    };
    addAndMakeVisible (referenceButton);

    loadRefButton.setTooltip ("Choose an audio file (WAV, AIFF, FLAC...) as the reference. Roger measures its loudness and its average spectrum.");
    loadRefButton.onClick = [this] { chooseReferenceFile(); };
    clearRefButton.setTooltip ("Remove the reference.");
    clearRefButton.onClick = [this] { proc.clearReference(); };

    matchButton.setTooltip ("Level-match the reference to your mix: play your mix for a while, then press Match. "
                            "Only used with the 'press Match' mode.");
    matchButton.onClick = [this]
    {
        if (snap.lufsIntegrated > -69.0f && snap.reference.valid)
            proc.setMatchOffset (snap.lufsIntegrated - snap.reference.lufs);
    };

    matchModeBox.addItem ("To mix (auto)", 1);
    matchModeBox.addItem ("To mix (press Match)", 2);
    matchModeBox.addItem ("Both to -14 LUFS", 3);
    matchModeBox.addItem ("Both to -16 LUFS", 4);
    matchModeBox.addItem ("Both to -23 LUFS", 5);
    matchModeBox.setSelectedId (matchMode + 1, juce::dontSendNotification);
    matchModeBox.setTooltip ("How the levels are matched before comparing. Auto keeps the reference at the loudness of your mix; "
                             "press Match does it once; the last three bring both to a target loudness (display only).");
    matchModeBox.onChange = [this]
    {
        matchMode = matchModeBox.getSelectedId() - 1;
        matchButton.setEnabled (matchMode == 1);
        saveSettings();
    };
    matchButton.setEnabled (matchMode == 1);

    refGainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    refGainSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, px (72.0f), px (22.0f));
    refGainSlider.setRange (-24.0, 24.0, 0.1);
    refGainSlider.setDoubleClickReturnValue (true, 0.0);
    refGainSlider.setTextValueSuffix (" dB");
    refGainSlider.setValue (proc.getRefGain(), juce::dontSendNotification);
    refGainSlider.setColour (juce::Slider::thumbColourId, refColour);
    refGainSlider.setColour (juce::Slider::trackColourId, refColour.withAlpha (0.5f));
    refGainSlider.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    refGainSlider.setColour (juce::Slider::textBoxOutlineColourId, gridColour);
    refGainSlider.setTooltip ("Manual gain of the reference curve, on top of the level matching. Double-click to reset.");
    refGainSlider.onValueChange = [this] { proc.setRefGain ((float) refGainSlider.getValue()); };

    for (auto* c : std::initializer_list<juce::Component*> { &loadRefButton, &clearRefButton, &matchButton, &matchModeBox, &refGainSlider })
        addChildComponent (*c); // hidden until the Reference mode is on
    proc.getSnapshot (snap);

    settingsButton.setTooltip ("Text size, peak labels, and options for the frequency solo (Shift + click and hold on the graph).");
    settingsButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (settingsButton);

    setResizable (true, true);
    setResizeLimits (860, 560, 2000, 1200);
    setSize (1100, 720);

    startTimerHz (30);
}

RogerEditor::~RogerEditor()
{
    stopTimer();
    proc.setSolo (false, 1000.0f); // never leave the solo on
    setLookAndFeel (nullptr);
}

void RogerEditor::addSlider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& tip,
                             const juce::String& paramId, std::unique_ptr<SliderAttachment>& att)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, px (72.0f), px (22.0f));
    s.setColour (juce::Slider::thumbColourId, mainColour);
    s.setColour (juce::Slider::trackColourId, mainColour.withAlpha (0.5f));
    s.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    s.setColour (juce::Slider::textBoxOutlineColourId, gridColour);
    s.setTooltip (tip);
    addAndMakeVisible (s);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    addAndMakeVisible (l);

    att = std::make_unique<SliderAttachment> (proc.apvts, paramId, s);
}

void RogerEditor::addCombo (juce::ComboBox& c, juce::Label& l, const juce::String& text, const juce::String& tip,
                            const juce::String& paramId, std::unique_ptr<ComboAttachment>& att)
{
    // The items must exist BEFORE the attachment is created.
    if (auto* choiceParam = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (paramId)))
        c.addItemList (choiceParam->choices, 1);

    c.setTooltip (tip);
    addAndMakeVisible (c);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    addAndMakeVisible (l);

    att = std::make_unique<ComboAttachment> (proc.apvts, paramId, c);
}

void RogerEditor::timerCallback()
{
    // the analysis runs on its own thread; here we only fetch the latest results
    proc.getSnapshot (snap);
    repaint();
}

void RogerEditor::resized()
{
    auto r = getLocalBounds().reduced (12);

    brandArea = r.removeFromBottom (px (18.0f));
    headerArea = r.removeFromTop (px (46.0f));
    r.removeFromTop (6);

    {
        auto tb = headerArea;
        tb.removeFromLeft (px (200.0f));
        const int gap = px (6.0f);
        int widths[5] = { px (60.0f), px (88.0f), px (66.0f), px (100.0f), px (104.0f) };
        int total = widths[0] + widths[1] + widths[2] + widths[3] + widths[4] + 8 * gap;

        if (total > tb.getWidth() && total > 0) // not enough room: shrink the buttons
        {
            const float f = (float) tb.getWidth() / (float) total;
            for (auto& w : widths)
                w = (int) ((float) w * f);
            total = tb.getWidth();
        }

        auto row = tb.removeFromRight (total);
        row = row.withSizeKeepingCentre (row.getWidth(), px (30.0f));
        modeLiveButton.setBounds (row.removeFromLeft (widths[0]));
        row.removeFromLeft (gap);
        modeAvgButton.setBounds (row.removeFromLeft (widths[1]));
        row.removeFromLeft (gap * 3);
        resetAvgButton.setBounds (row.removeFromLeft (widths[2]));
        row.removeFromLeft (gap);
        snapButton.setBounds (row.removeFromLeft (widths[3]));
        row.removeFromLeft (gap * 3);
        referenceButton.setBounds (row.removeFromLeft (widths[4]));
    }

    if (showZones || referenceMode)
    {
        panelArea = r.removeFromRight (px (referenceMode ? 290.0f : 260.0f)).toFloat();
        r.removeFromRight (10);
    }
    else
    {
        panelArea = {};
    }

    auto controls = r.removeFromBottom (px (62.0f));
    r.removeFromBottom (8);

    const int colW = controls.getWidth() / 6;
    auto place = [&] (juce::Label& l, juce::Component& c)
    {
        auto cell = controls.removeFromLeft (colW).reduced (4, 0);
        l.setBounds (cell.removeFromTop (px (20.0f)));
        c.setBounds (cell.removeFromTop (px (30.0f)));
    };
    place (slopeLabel, slopeSlider);
    place (smoothLabel, smoothBox);
    place (rangeLabel, rangeBox);
    place (sensLabel, sensSlider);
    place (fallLabel, fallSlider);
    place (channelLabel, channelBox);

    legendArea = r.removeFromTop (px (28.0f));
    auto legendRow = legendArea;
    zonesButton.setBounds (legendRow.removeFromRight (px (112.0f)).reduced (0, 1));
    legendRow.removeFromRight (8);
    settingsButton.setBounds (legendRow.removeFromRight (px (104.0f)).reduced (0, 1));

    graphArea = r.withTrimmedLeft (px (42.0f)).withTrimmedBottom (px (40.0f)).toFloat();

    layoutReferencePanel();
}

//==============================================================================
// Settings
void RogerEditor::loadSettings()
{
    juce::PropertiesFile pf (settingsOptions());

    textScalePercent = pf.getIntValue ("textScale", 130);
    soloSourceIndex = pf.getIntValue ("soloSource", 0);
    {
        const int c = soloSourceIndex;
        const bool valid = c == 0 || c == 1 || c == 2 || (c >= 10 && c < 10 + kNumSources) || (c >= 20 && c < 20 + kNumSources);
        if (! valid)
            soloSourceIndex = 0;
    }
    soloBwIndex = juce::jlimit (0, 2, pf.getIntValue ("soloBandwidth", 1));
    showPeaks = pf.getBoolValue ("showPeaks", true);
    matchMode = juce::jlimit (0, 4, pf.getIntValue ("matchMode", 0));

    // snap to a known preset
    int best = 0;
    for (int i = 0; i < (int) std::size (textScalePresets); ++i)
        if (std::abs (textScalePresets[i] - textScalePercent) < std::abs (textScalePresets[best] - textScalePercent))
            best = i;
    textScalePercent = textScalePresets[best];

    laf.setScale ((float) textScalePercent / 100.0f);
    proc.setSoloSource (soloSourceIndex);
    proc.setSoloBandwidth (soloBwTable[soloBwIndex]);
}

void RogerEditor::saveSettings() const
{
    juce::PropertiesFile pf (settingsOptions());
    pf.setValue ("textScale", textScalePercent);
    pf.setValue ("soloSource", soloSourceIndex);
    pf.setValue ("soloBandwidth", soloBwIndex);
    pf.setValue ("showPeaks", showPeaks);
    pf.setValue ("matchMode", matchMode);
    pf.saveIfNeeded();
}

void RogerEditor::applyTextScale()
{
    laf.setScale ((float) textScalePercent / 100.0f);
    sendLookAndFeelChange();

    for (auto* s : { &slopeSlider, &sensSlider, &fallSlider, &refGainSlider })
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, px (72.0f), px (22.0f));

    resized();
    repaint();
}

void RogerEditor::showSettingsMenu()
{
    juce::PopupMenu textMenu;
    for (int i = 0; i < (int) std::size (textScalePresets); ++i)
        textMenu.addItem (100 + i, textScaleNames[i], true, textScalePercent == textScalePresets[i]);

    juce::PopupMenu sourceMenu;
    sourceMenu.addItem (200, "This track + all sidechains", true, soloSourceIndex == 0);
    sourceMenu.addItem (201, "This track only", true, soloSourceIndex == 1);
    sourceMenu.addItem (202, "All sidechains only", true, soloSourceIndex == 2);
    sourceMenu.addSeparator();
    for (int k = 0; k < kNumSources; ++k)
        sourceMenu.addItem (200 + 10 + k, "This track + Sidechain " + juce::String (k + 1), true, soloSourceIndex == 10 + k);
    for (int k = 0; k < kNumSources; ++k)
        sourceMenu.addItem (200 + 20 + k, "Sidechain " + juce::String (k + 1) + " only", true, soloSourceIndex == 20 + k);

    juce::PopupMenu bwMenu;
    for (int i = 0; i < 3; ++i)
        bwMenu.addItem (300 + i, soloBwNames[i], true, soloBwIndex == i);

    juce::PopupMenu menu;
    menu.addSectionHeader ("Settings");
    menu.addSubMenu ("Text size", textMenu);
    menu.addSubMenu ("Solo listens to", sourceMenu);
    menu.addSubMenu ("Solo bandwidth", bwMenu);
    menu.addItem (400, "Show peak labels (frequency, note, cents)", true, showPeaks);

    juce::Component::SafePointer<RogerEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (settingsButton).withMinimumWidth (px (230.0f)),
                        [safe] (int result)
                        {
                            if (safe != nullptr && result != 0)
                                safe->handleSettingsResult (result);
                        });
}

void RogerEditor::handleSettingsResult (int result)
{
    if (result >= 100 && result < 200)
    {
        textScalePercent = textScalePresets[juce::jlimit (0, (int) std::size (textScalePresets) - 1, result - 100)];
        applyTextScale();
    }
    else if (result >= 200 && result < 300)
    {
        soloSourceIndex = result - 200;
        proc.setSoloSource (soloSourceIndex);
    }
    else if (result == 400)
    {
        showPeaks = ! showPeaks;
    }
    else if (result >= 300 && result < 400)
    {
        soloBwIndex = juce::jlimit (0, 2, result - 300);
        proc.setSoloBandwidth (soloBwTable[soloBwIndex]);
    }

    saveSettings();
    repaint();
}

//==============================================================================
// Zoom and solo
void RogerEditor::resetView()
{
    viewLo = fullLo;
    viewHi = fullHi;
}

void RogerEditor::setView (float anchorLog, float anchorFrac, float newSpan)
{
    const float fullSpan = fullHi - fullLo;
    const float span = juce::jlimit (minSpan, fullSpan, newSpan);

    float lo = anchorLog - anchorFrac * span;
    float hi = lo + span;

    if (lo < fullLo) { hi += fullLo - lo; lo = fullLo; }
    if (hi > fullHi) { lo -= hi - fullHi; hi = fullHi; }

    viewLo = juce::jmax (lo, fullLo);
    viewHi = juce::jmin (hi, fullHi);
}

float RogerEditor::logFromX (float x) const
{
    const float frac = juce::jlimit (0.0f, 1.0f, (x - graphArea.getX()) / graphArea.getWidth());
    return viewLo + frac * (viewHi - viewLo);
}

void RogerEditor::updateSolo()
{
    proc.setSolo (soloing, std::pow (10.0f, soloLog));
}

void RogerEditor::mouseDown (const juce::MouseEvent& e)
{
    if (! graphArea.contains (e.position) || ! e.mods.isLeftButtonDown())
        return;

    // Shift + click and hold: listen only to the frequency under the mouse
    // (the Shift key is the same on Windows and macOS)
    if (e.mods.isShiftDown())
    {
        soloing = true;
        soloLog = logFromX (e.position.x);
        updateSolo();
        return;
    }

    dragging = true;
    dragStartY = e.position.y;
    dragStartSpan = viewHi - viewLo;
    dragAnchorFrac = (e.position.x - graphArea.getX()) / graphArea.getWidth();
    dragAnchorLog = viewLo + dragAnchorFrac * dragStartSpan;
}

void RogerEditor::mouseDrag (const juce::MouseEvent& e)
{
    hoverPos = e.position;

    if (soloing)
    {
        soloLog = logFromX (e.position.x); // sweep the soloed frequency while holding
        updateSolo();
        return;
    }

    if (! dragging)
        return;

    // drag up = zoom in, drag down = zoom out, centred on the point you clicked
    const float dy = dragStartY - e.position.y;
    const float factor = std::exp (dy * 0.012f);
    setView (dragAnchorLog, dragAnchorFrac, dragStartSpan / factor);
}

void RogerEditor::mouseUp (const juce::MouseEvent&)
{
    dragging = false;

    if (soloing)
    {
        soloing = false;
        updateSolo();
    }
}

void RogerEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (graphArea.contains (e.position) && ! e.mods.isShiftDown())
        resetView();
}

void RogerEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! graphArea.contains (e.position))
        return;

    const float span = viewHi - viewLo;
    const float frac = (e.position.x - graphArea.getX()) / graphArea.getWidth();
    const float anchor = viewLo + frac * span;
    setView (anchor, frac, span / std::exp (w.deltaY * 1.5f));
}

void RogerEditor::mouseMove (const juce::MouseEvent& e)
{
    hoverPos = e.position;
}

void RogerEditor::mouseExit (const juce::MouseEvent&)
{
    hoverPos = { -1.0f, -1.0f };
}

//==============================================================================
void RogerEditor::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);

    constexpr int N = SpectrumEngine::numPoints;
    using Curve = SpectrumEngine::Curve;

    // Sidechain sources in use: source 1 is always present, the others only when the host enabled that input.
    const bool refView = referenceMode;
    std::vector<int> act;
    for (int k = 0; k < kNumSources; ++k)
        if (! refView && snap.enabled[(size_t) k])
            act.push_back (k);

    const int nAct = (int) act.size();
    const auto& s0 = snap.src[0];

    auto sideOf = [&] (int k) -> const Curve& { const auto& s = snap.src[(size_t) k]; return averageMode ? s.avgSide : s.side; };
    auto sevOf = [&] (int k) -> const Curve& { const auto& s = snap.src[(size_t) k]; return averageMode ? s.avgSeverity : s.severity; };
    auto peaksSideOf = [&] (int k) -> const std::vector<SpectrumEngine::Peak>&
    {
        const auto& s = snap.src[(size_t) k];
        return averageMode ? s.peaksAvgSide : s.peaksLiveSide;
    };
    auto labelOf = [&] (int k) { return nAct == 1 ? juce::String ("Sidechain") : "Sidechain " + juce::String (k + 1); };
    auto shortLabelOf = [&] (int k) { return nAct == 1 ? juce::String ("SC") : "SC" + juce::String (k + 1); };
    auto colourOf = [&] (int k) { return sourceColours[(size_t) k]; };

    // Reference view: the mix and the reference curve, both already level-matched
    Curve mixCurve {}, refCurve {};
    const bool refOk = refView && buildRefArrays (mixCurve, refCurve);
    const Curve& A = refView ? mixCurve : (averageMode ? s0.avgMain : s0.main);
    const auto& peaksA = averageMode ? s0.peaksAvgMain : s0.peaksLiveMain;

    const float maxDb = 0.0f;
    const float minDb = -rangeDbFromIndex ((int) proc.apvts.getRawParameterValue ("range")->load());
    const float vLo = viewLo;
    const float span = viewHi - viewLo;

    auto yOf = [&] (float db) { return graphArea.getY() + graphArea.getHeight() * (maxDb - db) / (maxDb - minDb); };
    auto xOfLog = [&] (float lg) { return graphArea.getX() + graphArea.getWidth() * (lg - vLo) / span; };

    // ---- legend, status and hint
    {
        const int ly = legendArea.getY(), lh = legendArea.getHeight();
        int x = (int) graphArea.getX();
        const auto lf = laf.font (15.0f);

        auto legendItem = [&] (const juce::String& text, juce::Colour c)
        {
            g.setColour (c);
            g.fillRoundedRectangle ((float) x, (float) ly + (float) lh * 0.5f - 2.0f, (float) px (16.0f), 4.0f, 2.0f);
            const int tw = (int) textWidth (lf, text) + px (6.0f);
            g.setFont (lf);
            g.drawText (text, x + px (22.0f), ly, tw, lh, juce::Justification::centredLeft);
            x += px (22.0f) + tw + px (14.0f);
        };

        legendItem (refView ? "Mix" : "This track", mainColour);
        if (refView)
        {
            if (snap.reference.valid)
                legendItem ("Reference", refColour);
        }
        else
        {
            for (int k : act)
                legendItem (labelOf (k), colourOf (k));
        }

        const int msgX = x + px (6.0f);
        const float msgW = (float) (settingsButton.getX() - px (10.0f) - msgX);

        if (msgW > 40.0f)
        {
            bool anySignal = refView && snap.lufsMomentary > -69.0f;
            for (int k : act)
                anySignal = anySignal || proc.getSidechainPeak (k) >= 0.00003f;

            if (! anySignal)
            {
                const auto f = laf.font (14.0f);
                const auto msg = refView ? fitText (f, msgW, { "No signal - play your mix", "No signal" })
                                         : fitText (f, msgW, { "No sidechain signal - enable it and pick the source track in your DAW",
                                                     "No sidechain signal - enable it in your DAW",
                                                     "No sidechain signal" });
                g.setColour (juce::Colour (0xffff8a65));
                g.setFont (f);
                g.drawText (msg, msgX, ly, (int) msgW, lh, juce::Justification::centredLeft);
            }
            else
            {
                const float zoom = (fullHi - fullLo) / span;
                const juce::String prefix = zoom > 1.02f ? "Zoom " + juce::String (zoom, 1) + "x  |  " : juce::String();
                const auto f = laf.font (13.0f);
                const auto msg = fitText (f, msgW, { prefix + "Drag: zoom  |  Shift+click: solo  |  Double-click: reset",
                                                     prefix + "Shift+click: solo",
                                                     prefix.trimEnd().replace ("|", "") });
                g.setColour (textColour);
                g.setFont (f);
                g.drawText (msg, msgX, ly, (int) msgW, lh, juce::Justification::centredRight);
            }
        }
    }

    // ---- graph background
    g.setColour (juce::Colour (0xff11171d));
    g.fillRoundedRectangle (graphArea, 4.0f);

    // ---- frequency grid
    g.setFont (laf.font (13.0f));
    {
        const float fLo = std::pow (10.0f, viewLo), fHi = std::pow (10.0f, viewHi);
        std::vector<float> ticks;
        const bool linear = fHi / fLo < 3.0f;

        if (linear)
        {
            const float rough = (fHi - fLo) / 8.0f;
            const float mag = std::pow (10.0f, std::floor (std::log10 (rough)));
            const float norm = rough / mag;
            const float step = (norm < 1.5f ? 1.0f : norm < 3.5f ? 2.0f : norm < 7.5f ? 5.0f : 10.0f) * mag;
            for (float f = std::ceil (fLo / step) * step; f <= fHi; f += step)
                ticks.push_back (f);
        }
        else
        {
            for (float decade = 10.0f; decade <= 10000.0f; decade *= 10.0f)
                for (int m = 1; m <= 9; ++m)
                    if (decade * (float) m >= fLo && decade * (float) m <= fHi)
                        ticks.push_back (decade * (float) m);
        }

        float lastLabelX = -1.0e9f;
        const float minLabelGap = (float) px (46.0f);
        for (float f : ticks)
        {
            const float x = xOfLog (std::log10 (f));
            g.setColour (gridColour);
            g.drawVerticalLine ((int) x, graphArea.getY(), graphArea.getBottom());

            bool wantLabel = linear;
            if (! linear)
            {
                const float mant = f / std::pow (10.0f, std::floor (std::log10 (f)));
                const int m = (int) std::round (mant);
                wantLabel = (m == 1 || m == 2 || m == 5);
            }

            if (wantLabel && x - lastLabelX >= minLabelGap)
            {
                g.setColour (textColour);
                g.drawText (tickLabel (f), (int) x - px (26.0f), (int) graphArea.getBottom() + 2, px (52.0f), px (16.0f),
                            juce::Justification::centred);
                lastLabelX = x;
            }
        }
    }

    // ---- level grid
    for (float db = maxDb; db >= minDb; db -= 10.0f)
    {
        const float y = yOf (db);
        g.setColour (gridColour);
        g.drawHorizontalLine ((int) y, graphArea.getX(), graphArea.getRight());
        g.setColour (textColour);
        g.drawText (juce::String ((int) db), (int) graphArea.getX() - px (40.0f), (int) y - px (8.0f), px (36.0f), px (16.0f),
                    juce::Justification::centredRight);
    }

    // ---- resample the curves every ~2.5 px so they can be drawn as smooth Bezier curves
    const int nSamp = juce::jmax (8, (int) (graphArea.getWidth() / 2.5f));
    const size_t nPts = (size_t) nSamp + 1;
    std::vector<float> sx (nPts), sa (nPts), sfa (nPts), smax (nPts), sref (nPts);
    std::vector<std::vector<float>> sb ((size_t) nAct, std::vector<float> (nPts)), sm = sb, ss = sb, sfb = sb;

    for (int j = 0; j <= nSamp; ++j)
    {
        const float frac = (float) j / (float) nSamp;
        const float lg = vLo + frac * span;
        const float fi = (lg - fullLo) / (fullHi - fullLo) * (float) (N - 1);
        const size_t J = (size_t) j;

        sx[J] = graphArea.getX() + frac * graphArea.getWidth();
        sa[J] = juce::jmax (cubicAt (A, fi), SpectrumEngine::floorDb);
        sfa[J] = juce::jmax (cubicAt (s0.frozenMain, fi), SpectrumEngine::floorDb);
        if (refOk)
            sref[J] = juce::jmax (cubicAt (refCurve, fi), SpectrumEngine::floorDb);

        float mx = 0.0f;
        for (int a = 0; a < nAct; ++a)
        {
            const int k = act[(size_t) a];
            const size_t Aa = (size_t) a;
            sb[Aa][J] = juce::jmax (cubicAt (sideOf (k), fi), SpectrumEngine::floorDb);
            sm[Aa][J] = juce::jmin (sa[J], sb[Aa][J]);
            ss[Aa][J] = juce::jlimit (0.0f, 1.0f, linearAt (sevOf (k), fi));
            sfb[Aa][J] = juce::jmax (cubicAt (snap.src[(size_t) k].frozenSide, fi), SpectrumEngine::floorDb);
            mx = juce::jmax (mx, ss[Aa][J]);
        }
        if (refOk)
        {
            const bool have = sa[J] > -140.0f && sref[J] > -140.0f;
            mx = have ? juce::jlimit (0.0f, 1.0f, (std::abs (sa[J] - sref[J]) - toleranceDb) / 6.0f) : 0.0f;
        }
        smax[J] = mx;
    }

    auto buildCurve = [&] (const std::vector<float>& ys, juce::Path& p)
    {
        p.clear();
        const int n = (int) ys.size();
        auto pt = [&] (int i)
        {
            i = juce::jlimit (0, n - 1, i);
            return juce::Point<float> (sx[(size_t) i], yOf (ys[(size_t) i]));
        };

        p.startNewSubPath (pt (0));
        for (int i = 0; i < n - 1; ++i)
        {
            const auto p0 = pt (i - 1), p1 = pt (i), p2 = pt (i + 1), p3 = pt (i + 2);
            p.cubicTo (p1 + (p2 - p0) / 6.0f, p2 - (p3 - p1) / 6.0f, p2);
        }
    };

    auto closeToBottom = [&] (juce::Path p)
    {
        p.lineTo (sx.back(), graphArea.getBottom());
        p.lineTo (sx.front(), graphArea.getBottom());
        p.closeSubPath();
        return p;
    };

    auto closeToTop = [&] (juce::Path p)
    {
        p.lineTo (sx.back(), graphArea.getY());
        p.lineTo (sx.front(), graphArea.getY());
        p.closeSubPath();
        return p;
    };

    // horizontal gradient following a collision severity along the frequency axis
    auto severityGradient = [&] (const std::vector<float>& sev, float alphaScale)
    {
        juce::ColourGradient grad (heatFade (sev.front(), alphaScale), sx.front(), 0.0f,
                                   heatFade (sev.back(), alphaScale), sx.back(), 0.0f, false);
        const int step = juce::jmax (1, nSamp / 90);
        for (int j = step; j < nSamp; j += step)
            grad.addColour ((double) j / (double) nSamp, heatFade (sev[(size_t) j], alphaScale));
        return grad;
    };

    juce::Path curveA, frozenA;
    std::vector<juce::Path> curveB ((size_t) nAct), curveMin ((size_t) nAct), frozenB ((size_t) nAct);
    buildCurve (sa, curveA);

    juce::Path refPath, tolUpper, tolLower;
    if (refOk)
    {
        buildCurve (sref, refPath);
        std::vector<float> up (nPts), lo (nPts);
        for (size_t j = 0; j < nPts; ++j)
        {
            up[j] = sref[j] + toleranceDb;
            lo[j] = sref[j] - toleranceDb;
        }
        buildCurve (up, tolUpper);
        buildCurve (lo, tolLower);
    }
    if (s0.hasFrozen)
        buildCurve (sfa, frozenA);

    for (int a = 0; a < nAct; ++a)
    {
        buildCurve (sb[(size_t) a], curveB[(size_t) a]);
        buildCurve (sm[(size_t) a], curveMin[(size_t) a]);
        if (s0.hasFrozen)
            buildCurve (sfb[(size_t) a], frozenB[(size_t) a]);
    }

    // ---- data (clipped to the graph)
    g.saveState();
    g.reduceClipRegion (graphArea.toNearestInt());

    // soft fills under each curve
    g.setGradientFill (juce::ColourGradient::vertical (mainColour.withAlpha (0.28f), graphArea.getY(),
                                                       mainColour.withAlpha (0.02f), graphArea.getBottom()));
    g.fillPath (closeToBottom (curveA));

    const float fillAlpha = nAct > 1 ? 0.18f : 0.28f;
    for (int a = 0; a < nAct; ++a)
    {
        const auto c = colourOf (act[(size_t) a]);
        g.setGradientFill (juce::ColourGradient::vertical (c.withAlpha (fillAlpha), graphArea.getY(),
                                                           c.withAlpha (0.02f), graphArea.getBottom()));
        g.fillPath (closeToBottom (curveB[(size_t) a]));
    }

    // overlap of this track with each source: the area under BOTH curves, coloured by collision severity
    for (int a = 0; a < nAct; ++a)
    {
        g.setGradientFill (severityGradient (ss[(size_t) a], 1.0f));
        g.fillPath (closeToBottom (curveMin[(size_t) a]));
    }

    if (refOk)
    {
        // tolerance band around the reference
        g.saveState();
        g.reduceClipRegion (closeToTop (tolLower));
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillPath (closeToBottom (tolUpper));
        g.restoreState();

        // where the mix has MORE than the reference: between the two curves, mix above
        g.saveState();
        g.reduceClipRegion (closeToTop (refPath));
        g.setColour (juce::Colour (0xffe5603a).withAlpha (0.40f));
        g.fillPath (closeToBottom (curveA));
        g.restoreState();

        // where the mix has LESS than the reference: between the two curves, mix below
        g.saveState();
        g.reduceClipRegion (closeToBottom (refPath));
        g.setColour (juce::Colour (0xff3b8fd9).withAlpha (0.40f));
        g.fillPath (closeToTop (curveA));
        g.restoreState();
    }

    // lines
    const juce::PathStrokeType stroke (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (mainColour);
    g.strokePath (curveA, stroke);
    for (int a = 0; a < nAct; ++a)
    {
        g.setColour (colourOf (act[(size_t) a]));
        g.strokePath (curveB[(size_t) a], stroke);
    }

    if (refOk)
    {
        g.setColour (refColour);
        g.strokePath (refPath, stroke);
    }

    // snapshot: dashed copies of the captured curves, for before / after comparisons
    if (s0.hasFrozen && ! refView)
    {
        const float dashes[] = { 7.0f, 5.0f };
        const juce::PathStrokeType thin (1.5f);
        juce::Path dashed;

        thin.createDashedStroke (dashed, frozenA, dashes, 2);
        g.setColour (mainColour.brighter (0.6f).withAlpha (0.9f));
        g.fillPath (dashed);

        for (int a = 0; a < nAct; ++a)
        {
            dashed.clear();
            thin.createDashedStroke (dashed, frozenB[(size_t) a], dashes, 2);
            g.setColour (colourOf (act[(size_t) a]).brighter (0.6f).withAlpha (0.9f));
            g.fillPath (dashed);
        }
    }

    // soloed frequency band
    if (soloing)
    {
        const float halfBwLog = 0.5f * proc.getSoloBandwidth() * std::log10 (2.0f);
        const float xc = xOfLog (soloLog);
        const float x0 = xOfLog (soloLog - halfBwLog), x1 = xOfLog (soloLog + halfBwLog);

        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.fillRect (x0, graphArea.getY(), x1 - x0, graphArea.getHeight());
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.drawVerticalLine ((int) xc, graphArea.getY(), graphArea.getBottom());
    }

    g.restoreState();

    // ---- main peaks: frequency, note and cents
    if (showPeaks)
    {
        g.saveState();
        g.reduceClipRegion (graphArea.toNearestInt());

        std::vector<juce::Rectangle<float>> used;
        const auto f = laf.font (12.0f);

        auto drawPeaks = [&] (const std::vector<SpectrumEngine::Peak>& peaks, const Curve& curve, juce::Colour col)
        {
            for (const auto& pk : peaks)
            {
                const float lg = std::log10 (pk.freq);
                if (lg < viewLo || lg > viewHi)
                    continue;

                const float fi = (lg - fullLo) / (fullHi - fullLo) * (float) (N - 1);
                const float x = xOfLog (lg);
                const float y = yOf (cubicAt (curve, fi));
                if (y > graphArea.getBottom() - 4.0f)
                    continue;

                const auto text = formatPeakFreq (pk.freq) + "  " + noteLabel (pk.freq);
                const float w = textWidth (f, text) + (float) px (12.0f);
                const float h = (float) px (18.0f);

                juce::Rectangle<float> box (x - w * 0.5f, y - h - (float) px (7.0f), w, h);
                box.setX (juce::jlimit (graphArea.getX() + 2.0f, graphArea.getRight() - w - 2.0f, box.getX()));
                if (box.getY() < graphArea.getY() + 2.0f)
                    box.setY (y + (float) px (7.0f));

                bool overlaps = false;
                for (const auto& u : used)
                    overlaps = overlaps || u.intersects (box);
                if (overlaps)
                    continue;

                used.push_back (box.expanded (2.0f));

                g.setColour (col);
                g.fillEllipse (x - 3.0f, y - 3.0f, 6.0f, 6.0f);
                g.setColour (juce::Colour (0xd8000000));
                g.fillRoundedRectangle (box, 4.0f);
                g.setColour (col);
                g.setFont (f);
                g.drawText (text, box.toNearestInt(), juce::Justification::centred);
            }
        };

        drawPeaks (peaksA, A, mainColour);
        for (int k : act)
            drawPeaks (peaksSideOf (k), sideOf (k), colourOf (k));

        g.restoreState();
    }

    // ---- badges: average / snapshot
    {
        float bx = graphArea.getX() + 8.0f;
        const float by = graphArea.getY() + 8.0f;

        auto badge = [&] (const juce::String& text, juce::Colour bg)
        {
            const auto bf = laf.font (12.0f, true);
            const float w = textWidth (bf, text) + (float) px (16.0f);
            const float h = (float) px (20.0f);
            g.setColour (bg);
            g.fillRoundedRectangle (bx, by, w, h, 4.0f);
            g.setColour (juce::Colours::white);
            g.setFont (bf);
            g.drawText (text, juce::Rectangle<float> (bx, by, w, h).toNearestInt(), juce::Justification::centred);
            bx += w + 6.0f;
        };

        if (averageMode)
            badge ("AVERAGE  " + formatDuration (refView ? s0.mixAvgSeconds : s0.avgSeconds), juce::Colour (0xff2a6f97));

        if (s0.hasFrozen)
            badge (juce::String ("SNAPSHOT (") + (s0.frozenWasAverage ? "average" : "live") + ")", juce::Colour (0xff6b4fa0));

        if (snap.channelMode == 1)
            badge ("SIDE", juce::Colour (0xff7b5ea7));
    }

    if (averageMode)
    {
        bool anyFrames = refView && s0.mixAvgFrames > 0;
        for (int k : act)
            anyFrames = anyFrames || snap.src[(size_t) k].avgFrames > 0;

        if (! anyFrames)
        {
            g.setColour (textColour);
            g.setFont (laf.font (15.0f));
            g.drawText (refView ? "Waiting for your mix to sound..." : "Waiting for both tracks to sound...", graphArea.toNearestInt(), juce::Justification::centred);
        }
    }

    if (soloing)
    {
        const auto label = "SOLO  " + formatFreq (std::pow (10.0f, soloLog));
        const auto f = laf.font (14.0f, true);
        const float w = textWidth (f, label) + (float) px (20.0f);
        const float h = (float) px (24.0f);
        auto box = juce::Rectangle<float> (xOfLog (soloLog) - w * 0.5f, graphArea.getY() + 6.0f, w, h);
        box.setX (juce::jlimit (graphArea.getX(), graphArea.getRight() - w, box.getX()));

        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (box, 5.0f);
        g.setColour (juce::Colours::black);
        g.setFont (f);
        g.drawText (label, box.toNearestInt(), juce::Justification::centred);
    }

    // ---- severity strip under the axis labels (the worst collision among all sources)
    {
        const auto strip = juce::Rectangle<float> (graphArea.getX(), graphArea.getBottom() + (float) px (22.0f),
                                                   graphArea.getWidth(), (float) px (10.0f));
        g.setColour (gridColour);
        g.fillRoundedRectangle (strip, 3.0f);

        g.saveState();
        g.reduceClipRegion (strip.toNearestInt());
        g.setGradientFill (severityGradient (smax, 1.4f));
        g.fillRect (strip);
        g.restoreState();
    }

    // ---- hover read-out
    if (graphArea.contains (hoverPos) && ! soloing)
    {
        const float lg = viewLo + (hoverPos.x - graphArea.getX()) / graphArea.getWidth() * span;
        const int idx = juce::jlimit (0, N - 1, (int) std::round ((lg - fullLo) / (fullHi - fullLo) * (float) (N - 1)));

        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawVerticalLine ((int) hoverPos.x, graphArea.getY(), graphArea.getBottom());

        auto text = formatFreq (std::pow (10.0f, logFreqs[(size_t) idx])) + "   track " + juce::String (A[(size_t) idx], 1) + " dB";
        float worst = 0.0f;
        for (int k : act)
        {
            text << "   " << (nAct == 1 ? juce::String ("sidechain") : shortLabelOf (k)) << " "
                 << juce::String (sideOf (k)[(size_t) idx], 1) << " dB";
            worst = juce::jmax (worst, sevOf (k)[(size_t) idx]);
        }
        if (refOk)
            text << "   reference " << juce::String (refCurve[(size_t) idx], 1) << " dB   difference "
                 << juce::String (A[(size_t) idx] - refCurve[(size_t) idx], 1) << " dB";
        else if (! refView)
            text << "   collision " << juce::String ((int) std::round (worst * 100.0f)) << "%";

        const auto f = laf.font (14.0f);
        const float bw = textWidth (f, text) + (float) px (20.0f);
        auto box = juce::Rectangle<float> (hoverPos.x + 12.0f, hoverPos.y + 12.0f, bw, (float) px (24.0f));
        if (box.getRight() > graphArea.getRight())
            box.setX (hoverPos.x - bw - 12.0f);

        g.setColour (juce::Colour (0xe0000000));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (juce::Colours::white);
        g.setFont (f);
        g.drawText (text, box.toNearestInt(), juce::Justification::centred);
    }

    // ---- side panel: reference comparison, or the overlap zones (only when opened with the button)
    if (refView)
    {
        paintReferencePanel (g);
    }
    else if (showZones)
    {
        auto p = panelArea;
        g.setColour (juce::Colour (0xff151b22));
        g.fillRoundedRectangle (p, 6.0f);

        g.setColour (juce::Colours::white);
        g.setFont (laf.font (16.0f, true));
        g.drawText (averageMode ? "OVERLAPS - AVERAGE" : "OVERLAPS", p.removeFromTop ((float) px (36.0f)).reduced (12, 0).toNearestInt(),
                    juce::Justification::centredLeft);

        // zones of every source, worst first
        struct ZoneRow { SpectrumEngine::Zone z; int source; };
        std::vector<ZoneRow> rows;
        for (int k : act)
            for (const auto& z : (averageMode ? snap.src[(size_t) k].zonesAvg : snap.src[(size_t) k].zonesLive))
                rows.push_back ({ z, k });

        std::sort (rows.begin(), rows.end(), [] (const ZoneRow& a, const ZoneRow& b) { return a.z.score > b.z.score; });

        if (rows.empty())
        {
            g.setColour (textColour);
            g.setFont (laf.font (14.0f));
            g.drawFittedText ("No relevant overlaps.\nPlay both tracks.",
                              p.reduced (12, 4).toNearestInt(), juce::Justification::topLeft, 3);
        }

        const char* names[] = { "MILD", "MODERATE", "CRITICAL" };
        const float rowH = (float) px (78.0f);

        for (const auto& r : rows)
        {
            if (p.getHeight() < rowH)
                break; // no more room (large text size): the worst zones come first

            const auto& z = r.z;
            auto row = p.removeFromTop (rowH).reduced (8, 3);
            const auto col = heat (juce::jmax (z.peak, 0.45f)).withAlpha (1.0f);

            g.setColour (col);
            g.fillRoundedRectangle (row.removeFromLeft (5.0f), 2.0f);
            row.removeFromLeft (8.0f);

            g.setColour (juce::Colours::white);
            g.setFont (laf.font (16.0f, true));
            g.drawText (formatFreq (z.fLo) + " - " + formatFreq (z.fHi),
                        row.removeFromTop ((float) px (26.0f)).toNearestInt(), juce::Justification::centredLeft);

            // level, peak frequency and its note
            const auto lf = laf.font (13.0f);
            const juce::String level = names[z.level];
            const auto line2 = fitText (lf, row.getWidth(),
                                        { level + "  |  peak " + formatFreq (z.fPeak) + " (" + noteLabel (z.fPeak) + ")",
                                          level + "  |  peak " + formatFreq (z.fPeak), level });
            g.setColour (col);
            g.setFont (lf);
            g.drawText (line2, row.removeFromTop ((float) px (22.0f)).toNearestInt(), juce::Justification::centredLeft);

            // which track is louder in this zone, and against which source (the quieter one is being masked)
            const float diff = z.diffDb;
            const auto L = labelOf (r.source);
            const auto S = shortLabelOf (r.source);
            const auto d = juce::String (std::abs (diff), 1);
            juce::String v1, v2, v3;
            juce::Colour dominanceColour = textColour;

            if (std::abs (diff) < 1.5f)
            {
                v1 = "Balanced vs " + L + " (" + d + " dB apart)";
                v2 = "Balanced vs " + S;
                v3 = "Balanced";
            }
            else if (diff > 0.0f)
            {
                v1 = "This track louder than " + L + " by " + d + " dB";
                v2 = "This track +" + d + " dB vs " + S;
                v3 = "+" + d + " dB (this track)";
                dominanceColour = mainColour;
            }
            else
            {
                v1 = L + " louder by " + d + " dB";
                v2 = S + " +" + d + " dB";
                v3 = v2;
                dominanceColour = colourOf (r.source);
            }

            g.setColour (dominanceColour);
            g.drawText (fitText (lf, row.getWidth(), { v1, v2, v3 }), row.toNearestInt(), juce::Justification::centredLeft);
        }
    }

    // ---- header: plugin name (the logo will replace this text)
    g.setColour (juce::Colours::white);
    g.setFont (laf.font (32.0f, true));
    g.drawText ("Roger", headerArea.withWidth (px (260.0f)), juce::Justification::centredLeft);

    // ---- brand
    g.setColour (textColour.withAlpha (0.7f));
    g.setFont (laf.font (13.0f));
    g.drawText ("Roger  -  Roher Audio", brandArea, juce::Justification::centredRight);

    // loudness of this track: momentary, short-term and integrated (since the last Reset)
    auto lufsText = [] (float v) { return v < -100.0f ? juce::String ("--") : juce::String (v, 1); };
    g.drawText ("LUFS    M " + lufsText (snap.lufsMomentary) + "     S " + lufsText (snap.lufsShortTerm)
                    + "     I " + lufsText (snap.lufsIntegrated),
                brandArea, juce::Justification::centredLeft);
}

//==============================================================================
// Reference comparison
void RogerEditor::chooseReferenceFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a reference track", juce::File(),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [&p = proc] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  p.loadReferenceFile (f);
                          });
}

// gain (dB) added to the mix curve and to the reference curve so both are at the same loudness
void RogerEditor::computeOffsets (float& mixOffset, float& refOffset) const
{
    const float refLufs = snap.reference.lufs, mixLufs = snap.lufsIntegrated;
    const bool mixKnown = mixLufs > -69.0f;
    const float manual = proc.getRefGain();
    mixOffset = 0.0f;

    switch (matchMode)
    {
        case 0:  refOffset = (mixKnown ? mixLufs - refLufs : 0.0f) + manual; break;      // to mix, automatic
        case 1:  refOffset = proc.getMatchOffset() + manual; break;                        // to mix, when Match is pressed
        default:
        {
            const float target = matchMode == 2 ? -14.0f : (matchMode == 3 ? -16.0f : -23.0f);
            mixOffset = mixKnown ? target - mixLufs : 0.0f;
            refOffset = (target - refLufs) + manual;
            break;
        }
    }
}

bool RogerEditor::buildRefArrays (SpectrumEngine::Curve& mix, SpectrumEngine::Curve& ref) const
{
    float mixOffset = 0.0f, refOffset = 0.0f;
    computeOffsets (mixOffset, refOffset);

    const auto& s0 = snap.src[0];
    const auto& mixSrc = averageMode ? s0.mixAvg : s0.main;
    const auto& refSrc = snap.channelMode == 1 ? snap.reference.side : snap.reference.mid;

    for (int i = 0; i < SpectrumEngine::numPoints; ++i)
    {
        const auto I = (size_t) i;
        mix[I] = mixSrc[I] <= SpectrumEngine::floorDb + 1.0f ? SpectrumEngine::floorDb : mixSrc[I] + mixOffset;
        ref[I] = refSrc[I] <= SpectrumEngine::floorDb + 1.0f ? SpectrumEngine::floorDb : refSrc[I] + refOffset;
    }

    return snap.reference.valid;
}

void RogerEditor::layoutReferencePanel()
{
    const bool visible = referenceMode;
    for (auto* c : std::initializer_list<juce::Component*> { &loadRefButton, &clearRefButton, &matchButton, &matchModeBox, &refGainSlider })
        c->setVisible (visible);

    if (! visible)
        return;

    auto p = panelArea.toNearestInt().reduced (px (10.0f), 0);
    p.removeFromTop (px (36.0f)); // title

    auto row = p.removeFromTop (px (30.0f));
    const int half = (row.getWidth() - 6) / 2;
    loadRefButton.setBounds (row.removeFromLeft (half));
    row.removeFromLeft (6);
    clearRefButton.setBounds (row);
    p.removeFromTop (px (4.0f));

    refInfoArea = p.removeFromTop (px (88.0f));

    matchModeBox.setBounds (p.removeFromTop (px (28.0f)));
    p.removeFromTop (px (4.0f));

    auto row2 = p.removeFromTop (px (28.0f));
    matchButton.setBounds (row2.removeFromLeft (px (74.0f)));
    row2.removeFromLeft (6);
    refGainSlider.setBounds (row2);

    p.removeFromTop (px (10.0f));
    refBandsArea = p;
}

void RogerEditor::paintReferencePanel (juce::Graphics& g)
{
    auto panel = panelArea;
    g.setColour (juce::Colour (0xff151b22));
    g.fillRoundedRectangle (panel, 6.0f);

    g.setColour (juce::Colours::white);
    g.setFont (laf.font (16.0f, true));
    g.drawText ("REFERENCE", panel.removeFromTop ((float) px (36.0f)).reduced (12, 0).toNearestInt(), juce::Justification::centredLeft);

    const auto& ref = snap.reference;
    const auto small = laf.font (13.0f);
    g.setFont (small);

    // ---- what is loaded and the loudness numbers
    {
        auto info = refInfoArea;
        const int lineH = px (21.0f);
        auto line = [&] (const juce::String& text, juce::Colour c)
        {
            g.setColour (c);
            g.drawText (fitText (small, (float) info.getWidth(), { text, text.substring (0, juce::jmax (6, text.length() - 8)) + "..." }),
                        info.removeFromTop (lineH), juce::Justification::centredLeft);
        };

        if (ref.loading)
            line ("Analysing...  " + juce::String ((int) std::round (ref.progress * 100.0f)) + "%", refColour);
        else if (ref.error.isNotEmpty())
            line (ref.error, juce::Colour (0xffff8a65));
        else if (ref.valid)
            line (ref.name + "  (" + formatDuration (ref.durationSeconds) + ")", juce::Colours::white);
        else
            line ("No reference loaded", textColour);

        float mixOffset = 0.0f, refOffset = 0.0f;
        computeOffsets (mixOffset, refOffset);

        if (ref.valid)
            line ("Reference: " + juce::String (ref.lufs, 1) + " LUFS", refColour);
        else
            line ("Press Load... to choose a song", textColour);

        line (snap.lufsIntegrated > -69.0f ? "Mix: " + juce::String (snap.lufsIntegrated, 1) + " LUFS (integrated)"
                                           : juce::String ("Mix: play your track"),
              mainColour);

        if (ref.valid && snap.lufsIntegrated > -69.0f)
            line ("Reference shown " + juce::String (refOffset >= 0.0f ? "+" : "") + juce::String (refOffset, 1) + " dB", textColour);
    }

    // ---- difference between the mix and the reference
    SpectrumEngine::Curve mix {}, refCurve {};
    const bool refOk = buildRefArrays (mix, refCurve);

    auto area = refBandsArea;
    g.setColour (textColour);

    if (! refOk)
    {
        g.setFont (laf.font (13.0f));
        g.drawFittedText ("Load a reference song to see how your mix differs from it.", area.reduced (4, 0), juce::Justification::topLeft, 3);
        return;
    }

    std::array<float, SpectrumEngine::numPoints> d {};
    std::array<bool, SpectrumEngine::numPoints> valid {};
    computeDiff (mix, refCurve, d, valid);

    int validCount = 0;
    for (bool v : valid)
        validCount += v ? 1 : 0;

    if (validCount < 100)
    {
        g.setFont (laf.font (13.0f));
        g.drawFittedText (averageMode ? "Play your mix: the average is being collected." : "Play your mix to compare it with the reference.",
                          area.reduced (4, 0), juce::Justification::topLeft, 3);
        return;
    }

    // broad bands (like a tonal balance meter)
    struct Band { const char* name; float lo, hi; };
    const Band bands[] = { { "Low  20-150 Hz", 20.0f, 150.0f }, { "Low-mid  150-800 Hz", 150.0f, 800.0f },
                           { "High-mid  0.8-5 kHz", 800.0f, 5000.0f }, { "High  5-20 kHz", 5000.0f, 20000.0f } };

    const int rowH = px (22.0f);
    g.setFont (small);

    for (const auto& b : bands)
    {
        float sum = 0.0f;
        int count = 0;
        for (int i = 0; i < SpectrumEngine::numPoints; ++i)
        {
            const float f = pointFrequency (i);
            if (valid[(size_t) i] && f >= b.lo && f < b.hi)
            {
                sum += d[(size_t) i];
                ++count;
            }
        }

        auto row = area.removeFromTop (rowH);
        const float mean = count > 0 ? sum / (float) count : 0.0f;

        auto labelArea = row.removeFromLeft ((int) ((float) row.getWidth() * 0.46f));
        auto valueArea = row.removeFromRight (px (64.0f));
        auto barArea = row.reduced (4, px (6.0f));

        g.setColour (juce::Colours::white);
        g.drawText (fitText (small, (float) labelArea.getWidth(), { b.name, juce::String (b.name).upToFirstOccurrenceOf ("  ", false, false) }),
                    labelArea, juce::Justification::centredLeft);

        g.setColour (juce::Colour (0xff232b33));
        g.fillRoundedRectangle (barArea.toFloat(), 2.0f);

        if (count > 0)
        {
            const float half = (float) barArea.getWidth() * 0.5f;
            const float len = juce::jlimit (-1.0f, 1.0f, mean / 9.0f) * half;
            const auto colour = std::abs (mean) < toleranceDb ? juce::Colour (0xff8c99a6)
                                                              : (mean > 0.0f ? juce::Colour (0xffe5603a) : juce::Colour (0xff3b8fd9));
            g.setColour (colour);
            g.fillRect ((float) barArea.getCentreX() + juce::jmin (0.0f, len), (float) barArea.getY(), std::abs (len), (float) barArea.getHeight());
            g.setColour (juce::Colours::white);
            g.drawText ((mean >= 0.0f ? "+" : "") + juce::String (mean, 1) + " dB", valueArea, juce::Justification::centredRight);
        }
    }

    // biggest differences
    area.removeFromTop (px (8.0f));
    g.setColour (textColour);
    g.setFont (laf.font (12.0f, true));
    g.drawText ("BIGGEST DIFFERENCES", area.removeFromTop (px (20.0f)), juce::Justification::centredLeft);

    const auto zones = findDiffZones (d, valid);
    if (zones.empty())
    {
        g.setFont (small);
        g.drawText ("Within +-3 dB of the reference", area.removeFromTop (rowH), juce::Justification::centredLeft);
        return;
    }

    for (const auto& z : zones)
    {
        if (area.getHeight() < px (44.0f))
            break;

        auto row = area.removeFromTop (px (44.0f)).reduced (0, 2);
        const auto colour = z.mean > 0.0f ? juce::Colour (0xffe5603a) : juce::Colour (0xff3b8fd9);

        g.setColour (colour);
        g.fillRoundedRectangle (row.removeFromLeft (5).toFloat(), 2.0f);
        row.removeFromLeft (8);

        g.setColour (juce::Colours::white);
        g.setFont (laf.font (14.0f, true));
        g.drawText (formatFreq (z.fLo) + " - " + formatFreq (z.fHi), row.removeFromTop (row.getHeight() / 2), juce::Justification::centredLeft);

        g.setColour (colour);
        g.setFont (small);
        const juce::String d1 = juce::String (std::abs (z.mean), 1);
        g.drawText (fitText (small, (float) row.getWidth(),
                             { z.mean > 0.0f ? "Mix has " + d1 + " dB more" : "Mix has " + d1 + " dB less", (z.mean > 0.0f ? "+" : "-") + d1 + " dB" }),
                    row, juce::Justification::centredLeft);
    }
}
