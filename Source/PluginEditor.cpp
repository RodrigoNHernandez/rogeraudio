#include "PluginEditor.h"

#include <initializer_list>

#include "NoteName.h"

namespace
{
const juce::Colour bgColour { 0xff0f1318 };
const juce::Colour gridColour { 0xff232b33 };
const juce::Colour textColour { 0xff8c99a6 };
const juce::Colour mainColour { 0xff4fc3f7 };  // this track
const juce::Colour sideColour { 0xffe040fb };  // sidechain track

const float fullLo = std::log10 (SpectrumEngine::minFreq);
const float fullHi = std::log10 (SpectrumEngine::maxFreq);
constexpr float minSpan = 0.12f; // smallest visible window, in decades

constexpr int textScalePresets[] = { 100, 115, 130, 150, 175 };
const char* const textScaleNames[] = { "Small (100%)", "Medium (115%)", "Large (130%)",
                                       "Extra large (150%)", "Huge (175%)" };
const char* const soloSourceNames[] = { "This track + Sidechain", "This track only", "Sidechain only" };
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
    proc.getSnapshot (snap);

    settingsButton.setTooltip ("Text size, and options for the frequency solo (Shift + click and hold on the graph).");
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
        int widths[4] = { px (60.0f), px (88.0f), px (66.0f), px (100.0f) };
        int total = widths[0] + widths[1] + widths[2] + widths[3] + 4 * gap;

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
    }

    if (showZones)
    {
        panelArea = r.removeFromRight (px (260.0f)).toFloat();
        r.removeFromRight (10);
    }
    else
    {
        panelArea = {};
    }

    auto controls = r.removeFromBottom (px (62.0f));
    r.removeFromBottom (8);

    const int colW = controls.getWidth() / 5;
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

    legendArea = r.removeFromTop (px (28.0f));
    auto legendRow = legendArea;
    zonesButton.setBounds (legendRow.removeFromRight (px (112.0f)).reduced (0, 1));
    legendRow.removeFromRight (8);
    settingsButton.setBounds (legendRow.removeFromRight (px (104.0f)).reduced (0, 1));

    graphArea = r.withTrimmedLeft (px (42.0f)).withTrimmedBottom (px (40.0f)).toFloat();
}

//==============================================================================
// Settings
void RogerEditor::loadSettings()
{
    juce::PropertiesFile pf (settingsOptions());

    textScalePercent = pf.getIntValue ("textScale", 130);
    soloSourceIndex = juce::jlimit (0, 2, pf.getIntValue ("soloSource", 0));
    soloBwIndex = juce::jlimit (0, 2, pf.getIntValue ("soloBandwidth", 1));
    showPeaks = pf.getBoolValue ("showPeaks", true);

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
    pf.saveIfNeeded();
}

void RogerEditor::applyTextScale()
{
    laf.setScale ((float) textScalePercent / 100.0f);
    sendLookAndFeelChange();

    for (auto* s : { &slopeSlider, &sensSlider, &fallSlider })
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
    for (int i = 0; i < 3; ++i)
        sourceMenu.addItem (200 + i, soloSourceNames[i], true, soloSourceIndex == i);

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
        soloSourceIndex = juce::jlimit (0, 2, result - 200);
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
    const auto& A = averageMode ? snap.avgMain : snap.main;
    const auto& B = averageMode ? snap.avgSide : snap.side;
    const auto& S = averageMode ? snap.avgSeverity : snap.severity;
    const auto& zones = averageMode ? snap.zonesAvg : snap.zonesLive;
    const auto& peaksA = averageMode ? snap.peaksAvgMain : snap.peaksLiveMain;
    const auto& peaksB = averageMode ? snap.peaksAvgSide : snap.peaksLiveSide;

    const float maxDb = 0.0f;
    const float minDb = -rangeDbFromIndex ((int) proc.apvts.getRawParameterValue ("range")->load());
    const float vLo = viewLo;
    const float span = viewHi - viewLo;

    auto yOf = [&] (float db) { return graphArea.getY() + graphArea.getHeight() * (maxDb - db) / (maxDb - minDb); };
    auto xOfLog = [&] (float lg) { return graphArea.getX() + graphArea.getWidth() * (lg - vLo) / span; };

    // ---- legend, status and hint
    {
        const int ly = legendArea.getY(), lh = legendArea.getHeight();
        const int lx = (int) graphArea.getX();

        g.setFont (laf.font (15.0f));
        g.setColour (mainColour);
        g.fillRoundedRectangle ((float) lx, (float) ly + (float) lh * 0.5f - 2.0f, (float) px (16.0f), 4.0f, 2.0f);
        g.drawText ("This track", lx + px (22.0f), ly, px (100.0f), lh, juce::Justification::centredLeft);
        g.setColour (sideColour);
        g.fillRoundedRectangle ((float) (lx + px (130.0f)), (float) ly + (float) lh * 0.5f - 2.0f, (float) px (16.0f), 4.0f, 2.0f);
        g.drawText ("Sidechain", lx + px (152.0f), ly, px (96.0f), lh, juce::Justification::centredLeft);

        const int msgX = lx + px (256.0f);
        const float msgW = (float) (settingsButton.getX() - px (10.0f) - msgX);

        if (msgW > 40.0f)
        {
            if (proc.getSidechainPeak() < 0.00003f)
            {
                const auto f = laf.font (14.0f);
                const auto msg = fitText (f, msgW, { "No sidechain signal - enable it and pick the source track in your DAW",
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
    std::vector<float> sx ((size_t) nSamp + 1), sa (sx.size()), sb (sx.size()), sm (sx.size()), ss (sx.size()),
        sfa (sx.size()), sfb (sx.size());

    for (int j = 0; j <= nSamp; ++j)
    {
        const float frac = (float) j / (float) nSamp;
        const float lg = vLo + frac * span;
        const float fi = (lg - fullLo) / (fullHi - fullLo) * (float) (N - 1);

        sx[(size_t) j] = graphArea.getX() + frac * graphArea.getWidth();
        sa[(size_t) j] = juce::jmax (cubicAt (A, fi), SpectrumEngine::floorDb);
        sb[(size_t) j] = juce::jmax (cubicAt (B, fi), SpectrumEngine::floorDb);
        sm[(size_t) j] = juce::jmin (sa[(size_t) j], sb[(size_t) j]);
        sfa[(size_t) j] = juce::jmax (cubicAt (snap.frozenMain, fi), SpectrumEngine::floorDb);
        sfb[(size_t) j] = juce::jmax (cubicAt (snap.frozenSide, fi), SpectrumEngine::floorDb);
        ss[(size_t) j] = juce::jlimit (0.0f, 1.0f, linearAt (S, fi));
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

    // horizontal gradient following the collision severity along the frequency axis
    auto severityGradient = [&] (float alphaScale)
    {
        juce::ColourGradient grad (heatFade (ss.front(), alphaScale), sx.front(), 0.0f,
                                   heatFade (ss.back(), alphaScale), sx.back(), 0.0f, false);
        const int step = juce::jmax (1, nSamp / 90);
        for (int j = step; j < nSamp; j += step)
            grad.addColour ((double) j / (double) nSamp, heatFade (ss[(size_t) j], alphaScale));
        return grad;
    };

    juce::Path curveA, curveB, curveMin;
    buildCurve (sa, curveA);
    buildCurve (sb, curveB);
    buildCurve (sm, curveMin);

    juce::Path frozenA, frozenB;
    if (snap.hasFrozen)
    {
        buildCurve (sfa, frozenA);
        buildCurve (sfb, frozenB);
    }

    // ---- data (clipped to the graph)
    g.saveState();
    g.reduceClipRegion (graphArea.toNearestInt());

    // soft fills under each curve
    g.setGradientFill (juce::ColourGradient::vertical (mainColour.withAlpha (0.28f), graphArea.getY(),
                                                       mainColour.withAlpha (0.02f), graphArea.getBottom()));
    g.fillPath (closeToBottom (curveA));
    g.setGradientFill (juce::ColourGradient::vertical (sideColour.withAlpha (0.28f), graphArea.getY(),
                                                       sideColour.withAlpha (0.02f), graphArea.getBottom()));
    g.fillPath (closeToBottom (curveB));

    // overlap: everything under BOTH curves, coloured by collision severity
    g.setGradientFill (severityGradient (1.0f));
    g.fillPath (closeToBottom (curveMin));

    // lines
    const juce::PathStrokeType stroke (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (mainColour);
    g.strokePath (curveA, stroke);
    g.setColour (sideColour);
    g.strokePath (curveB, stroke);

    // snapshot: dashed copies of the captured curves, for before / after comparisons
    if (snap.hasFrozen)
    {
        const float dashes[] = { 7.0f, 5.0f };
        const juce::PathStrokeType thin (1.5f);
        juce::Path dashed;

        thin.createDashedStroke (dashed, frozenA, dashes, 2);
        g.setColour (mainColour.brighter (0.6f).withAlpha (0.9f));
        g.fillPath (dashed);

        dashed.clear();
        thin.createDashedStroke (dashed, frozenB, dashes, 2);
        g.setColour (sideColour.brighter (0.6f).withAlpha (0.9f));
        g.fillPath (dashed);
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

        auto drawPeaks = [&] (const std::vector<SpectrumEngine::Peak>& peaks,
                              const std::array<float, SpectrumEngine::numPoints>& curve, juce::Colour col)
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
        drawPeaks (peaksB, B, sideColour);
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
            badge ("AVERAGE  " + formatDuration (snap.avgSeconds), juce::Colour (0xff2a6f97));

        if (snap.hasFrozen)
            badge (juce::String ("SNAPSHOT (") + (snap.frozenWasAverage ? "average" : "live") + ")", juce::Colour (0xff6b4fa0));
    }

    if (averageMode && snap.avgFrames == 0)
    {
        g.setColour (textColour);
        g.setFont (laf.font (15.0f));
        g.drawText ("Waiting for both tracks to sound...", graphArea.toNearestInt(), juce::Justification::centred);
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

    // ---- severity strip under the axis labels
    {
        const auto strip = juce::Rectangle<float> (graphArea.getX(), graphArea.getBottom() + (float) px (22.0f),
                                                   graphArea.getWidth(), (float) px (10.0f));
        g.setColour (gridColour);
        g.fillRoundedRectangle (strip, 3.0f);

        g.saveState();
        g.reduceClipRegion (strip.toNearestInt());
        g.setGradientFill (severityGradient (1.4f));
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

        const auto text = formatFreq (std::pow (10.0f, logFreqs[(size_t) idx]))
                          + "   track " + juce::String (A[(size_t) idx], 1)
                          + " dB   sidechain " + juce::String (B[(size_t) idx], 1)
                          + " dB   collision " + juce::String ((int) std::round (S[(size_t) idx] * 100.0f)) + "%";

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

    // ---- overlap zones panel (only when opened with the button)
    if (showZones)
    {
        auto p = panelArea;
        g.setColour (juce::Colour (0xff151b22));
        g.fillRoundedRectangle (p, 6.0f);

        g.setColour (juce::Colours::white);
        g.setFont (laf.font (16.0f, true));
        g.drawText (averageMode ? "OVERLAPS - AVERAGE" : "OVERLAPS", p.removeFromTop ((float) px (36.0f)).reduced (12, 0).toNearestInt(), juce::Justification::centredLeft);

        if (zones.empty())
        {
            g.setColour (textColour);
            g.setFont (laf.font (14.0f));
            g.drawFittedText ("No relevant overlaps.\nPlay both tracks.",
                              p.reduced (12, 4).toNearestInt(), juce::Justification::topLeft, 3);
        }

        const char* names[] = { "MILD", "MODERATE", "CRITICAL" };
        const float rowH = (float) px (78.0f);

        for (const auto& z : zones)
        {
            if (p.getHeight() < rowH)
                break; // no more room (large text size): the worst zones come first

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

            // which track is louder in this zone (the quieter one is the one being masked)
            juce::String dominance;
            juce::Colour dominanceColour = textColour;
            const float diff = z.diffDb;

            if (std::abs (diff) < 1.5f)
            {
                dominance = "Balanced (" + juce::String (std::abs (diff), 1) + " dB apart)";
            }
            else if (diff > 0.0f)
            {
                dominance = "This track louder by " + juce::String (diff, 1) + " dB";
                dominanceColour = mainColour;
            }
            else
            {
                dominance = "Sidechain louder by " + juce::String (-diff, 1) + " dB";
                dominanceColour = sideColour;
            }

            g.setColour (dominanceColour);
            g.drawText (fitText (lf, row.getWidth(), { dominance, dominance.upToFirstOccurrenceOf (" by", false, false) }),
                        row.toNearestInt(), juce::Justification::centredLeft);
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
}
