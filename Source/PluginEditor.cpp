#include "PluginEditor.h"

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

juce::Colour heat (float s)
{
    s = juce::jlimit (0.0f, 1.0f, s);
    const juce::Colour lo { 0xff3b6ea5 }, mid { 0xfff2a900 }, hi { 0xffe5202a };
    const auto c = s < 0.5f ? lo.interpolatedWith (mid, s / 0.5f)
                            : mid.interpolatedWith (hi, (s - 0.5f) / 0.5f);
    return c.withAlpha (0.15f + 0.65f * s);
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

float rangeDbFromIndex (int idx)
{
    static constexpr float table[] = { 60.0f, 90.0f, 120.0f };
    return table[juce::jlimit (0, 2, idx)];
}
} // namespace

//==============================================================================
RogerEditor::RogerEditor (RogerProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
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

    setResizable (true, true);
    setResizeLimits (700, 450, 1800, 1000);
    setSize (900, 560);

    lastTick = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (30);
}

RogerEditor::~RogerEditor()
{
    stopTimer();
}

void RogerEditor::addSlider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& tip,
                             const juce::String& paramId, std::unique_ptr<SliderAttachment>& att)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
    s.setColour (juce::Slider::thumbColourId, mainColour);
    s.setColour (juce::Slider::trackColourId, mainColour.withAlpha (0.5f));
    s.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    s.setColour (juce::Slider::textBoxOutlineColourId, gridColour);
    s.setTooltip (tip);
    addAndMakeVisible (s);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    l.setFont (juce::FontOptions (12.0f));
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
    l.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (l);

    att = std::make_unique<ComboAttachment> (proc.apvts, paramId, c);
}

void RogerEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) ((now - lastTick) * 0.001);
    lastTick = now;

    proc.updateAnalysis (dt);
    repaint();
}

void RogerEditor::resized()
{
    auto r = getLocalBounds().reduced (12);

    if (showZones)
    {
        panelArea = r.removeFromRight (230).toFloat();
        r.removeFromRight (10);
    }
    else
    {
        panelArea = {};
    }

    auto controls = r.removeFromBottom (52);
    r.removeFromBottom (8);

    const int colW = controls.getWidth() / 5;
    auto place = [&] (juce::Label& l, juce::Component& c)
    {
        auto cell = controls.removeFromLeft (colW).reduced (4, 0);
        l.setBounds (cell.removeFromTop (18));
        c.setBounds (cell.removeFromTop (26));
    };
    place (slopeLabel, slopeSlider);
    place (smoothLabel, smoothBox);
    place (rangeLabel, rangeBox);
    place (sensLabel, sensSlider);
    place (fallLabel, fallSlider);

    auto legendRow = r.removeFromTop (24);
    zonesButton.setBounds (legendRow.removeFromRight (100).reduced (0, 1));

    graphArea = r.withTrimmedLeft (34).withTrimmedBottom (34).toFloat();
}

//==============================================================================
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

void RogerEditor::mouseDown (const juce::MouseEvent& e)
{
    if (! graphArea.contains (e.position) || ! e.mods.isLeftButtonDown())
        return;

    dragging = true;
    dragStartY = e.position.y;
    dragStartSpan = viewHi - viewLo;
    dragAnchorFrac = (e.position.x - graphArea.getX()) / graphArea.getWidth();
    dragAnchorLog = viewLo + dragAnchorFrac * dragStartSpan;
}

void RogerEditor::mouseDrag (const juce::MouseEvent& e)
{
    hoverPos = e.position;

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
}

void RogerEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (graphArea.contains (e.position))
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

    const auto& eng = proc.getEngine();
    const auto& A = eng.getMainCurve();
    const auto& B = eng.getSideCurve();
    const auto& S = eng.getSeverity();
    constexpr int N = SpectrumEngine::numPoints;

    const float maxDb = 0.0f;
    const float minDb = -rangeDbFromIndex ((int) proc.apvts.getRawParameterValue ("range")->load());
    const float vLo = viewLo;
    const float span = viewHi - viewLo;

    auto yOf = [&] (float db) { return graphArea.getY() + graphArea.getHeight() * (maxDb - db) / (maxDb - minDb); };
    auto xOfLog = [&] (float lg) { return graphArea.getX() + graphArea.getWidth() * (lg - vLo) / span; };
    auto xOf = [&] (int i) { return xOfLog (logFreqs[(size_t) i]); };

    // ---- legend, status and zoom hint
    {
        const int ly = (int) graphArea.getY() - 22;
        const int lx = (int) graphArea.getX();

        g.setFont (13.0f);
        g.setColour (mainColour);
        g.fillRect (lx, ly + 6, 14, 4);
        g.drawText ("This track", lx + 20, ly, 80, 18, juce::Justification::centredLeft);
        g.setColour (sideColour);
        g.fillRect (lx + 110, ly + 6, 14, 4);
        g.drawText ("Sidechain", lx + 130, ly, 80, 18, juce::Justification::centredLeft);

        if (proc.getSidechainPeak() < 0.00003f)
        {
            g.setColour (juce::Colour (0xffff8a65));
            g.drawText ("No sidechain signal - enable it and pick the source track in your DAW",
                        lx + 230, ly, juce::jmax (100, (int) graphArea.getWidth() - 360), 18,
                        juce::Justification::centredLeft);
        }
        else
        {
            const float zoom = (fullHi - fullLo) / span;
            juce::String hint = "Drag up/down: zoom  |  Double-click: reset";
            if (zoom > 1.02f)
                hint = "Zoom " + juce::String (zoom, 1) + "x  |  " + hint;

            g.setColour (textColour);
            g.setFont (11.0f);
            g.drawText (hint, (int) graphArea.getRight() - 100 - 360, ly, 355, 18, juce::Justification::centredRight);
        }
    }

    // ---- frequency grid
    g.setFont (11.0f);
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

            if (wantLabel && x - lastLabelX >= 38.0f)
            {
                g.setColour (textColour);
                g.drawText (tickLabel (f), (int) x - 22, (int) graphArea.getBottom() + 2, 44, 14, juce::Justification::centred);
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
        g.drawText (juce::String ((int) db), (int) graphArea.getX() - 32, (int) y - 7, 28, 14,
                    juce::Justification::centredRight);
    }

    // ---- data (clipped to the graph)
    g.saveState();
    g.reduceClipRegion (graphArea.toNearestInt());

    // overlap shading: everything under BOTH curves, coloured by severity
    for (int i = 0; i < N - 1; ++i)
    {
        const float x0 = xOf (i), x1 = xOf (i + 1);
        if (x1 < graphArea.getX() || x0 > graphArea.getRight())
            continue;

        const float level = juce::jmin (A[(size_t) i], B[(size_t) i]);
        const float sev = S[(size_t) i];

        if (level <= minDb || sev < 0.02f)
            continue;

        const float y = yOf (level);
        g.setColour (heat (sev));
        g.fillRect (x0, y, x1 - x0 + 0.6f, graphArea.getBottom() - y);
    }

    auto drawCurve = [&] (const std::array<float, SpectrumEngine::numPoints>& c, juce::Colour col)
    {
        juce::Path path;
        bool started = false;
        for (int i = 0; i < N; ++i)
        {
            const float x = xOf (i);
            if (x < graphArea.getX() - 4.0f || x > graphArea.getRight() + 4.0f)
                continue;

            const float y = yOf (c[(size_t) i]);
            if (! started)
            {
                path.startNewSubPath (x, y);
                started = true;
            }
            else
            {
                path.lineTo (x, y);
            }
        }
        g.setColour (col);
        g.strokePath (path, juce::PathStrokeType (1.6f));
    };
    drawCurve (A, mainColour);
    drawCurve (B, sideColour);

    g.restoreState();

    // ---- severity strip under the axis labels
    {
        const float sy = graphArea.getBottom() + 18.0f;
        g.setColour (gridColour);
        g.fillRect (graphArea.getX(), sy, graphArea.getWidth(), 10.0f);

        g.saveState();
        g.reduceClipRegion (juce::Rectangle<int> ((int) graphArea.getX(), (int) sy, (int) graphArea.getWidth(), 10));
        for (int i = 0; i < N - 1; ++i)
        {
            if (S[(size_t) i] < 0.02f)
                continue;

            const float x0 = xOf (i), x1 = xOf (i + 1);
            if (x1 < graphArea.getX() || x0 > graphArea.getRight())
                continue;

            g.setColour (heat (S[(size_t) i]).withAlpha (0.95f));
            g.fillRect (x0, sy, x1 - x0 + 0.6f, 10.0f);
        }
        g.restoreState();
    }

    // ---- hover read-out
    if (graphArea.contains (hoverPos))
    {
        const float lg = viewLo + (hoverPos.x - graphArea.getX()) / graphArea.getWidth() * span;
        const int idx = juce::jlimit (0, N - 1, (int) std::round ((lg - fullLo) / (fullHi - fullLo) * (float) (N - 1)));

        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawVerticalLine ((int) xOf (idx), graphArea.getY(), graphArea.getBottom());

        const auto text = formatFreq (eng.getFrequency (idx))
                          + "   track " + juce::String (A[(size_t) idx], 1)
                          + " dB   sidechain " + juce::String (B[(size_t) idx], 1)
                          + " dB   collision " + juce::String ((int) std::round (S[(size_t) idx] * 100.0f)) + "%";

        auto box = juce::Rectangle<float> (hoverPos.x + 12.0f, hoverPos.y + 12.0f, 340.0f, 20.0f);
        if (box.getRight() > graphArea.getRight())
            box.setX (hoverPos.x - 352.0f);

        g.setColour (juce::Colour (0xe0000000));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (juce::Colours::white);
        g.setFont (12.0f);
        g.drawText (text, box.toNearestInt(), juce::Justification::centred);
    }

    // ---- overlap zones panel (only when opened with the button)
    if (showZones)
    {
        auto p = panelArea;
        g.setColour (juce::Colour (0xff151b22));
        g.fillRoundedRectangle (p, 6.0f);

        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText ("OVERLAPS", p.removeFromTop (30).reduced (12, 0).toNearestInt(), juce::Justification::centredLeft);

        const auto& zones = eng.getZones();

        if (zones.empty())
        {
            g.setColour (textColour);
            g.setFont (12.0f);
            g.drawFittedText ("No relevant overlaps.\nPlay both tracks.",
                              p.reduced (12, 4).toNearestInt(), juce::Justification::topLeft, 3);
        }

        const char* names[] = { "MILD", "MODERATE", "CRITICAL" };

        for (const auto& z : zones)
        {
            auto row = p.removeFromTop (50).reduced (8, 3);
            const auto col = heat (juce::jmax (z.peak, 0.45f)).withAlpha (1.0f);

            g.setColour (col);
            g.fillRoundedRectangle (row.removeFromLeft (5.0f), 2.0f);
            row.removeFromLeft (8.0f);

            g.setColour (juce::Colours::white);
            g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
            g.drawText (formatFreq (z.fLo) + " - " + formatFreq (z.fHi),
                        row.removeFromTop (22.0f).toNearestInt(), juce::Justification::centredLeft);

            g.setColour (col);
            g.setFont (12.0f);
            g.drawText (juce::String (names[z.level]) + "  |  peak " + formatFreq (z.fPeak),
                        row.toNearestInt(), juce::Justification::centredLeft);
        }
    }
}
