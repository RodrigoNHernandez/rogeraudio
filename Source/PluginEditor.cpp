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

float rangeDbFromIndex (int idx)
{
    static constexpr float table[] = { 60.0f, 90.0f, 120.0f };
    return table[juce::jlimit (0, 2, idx)];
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
    setResizeLimits (800, 520, 1900, 1100);
    setSize (1000, 660);

    lastTick = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (30);
}

RogerEditor::~RogerEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void RogerEditor::addSlider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& tip,
                             const juce::String& paramId, std::unique_ptr<SliderAttachment>& att)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
    s.setColour (juce::Slider::thumbColourId, mainColour);
    s.setColour (juce::Slider::trackColourId, mainColour.withAlpha (0.5f));
    s.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    s.setColour (juce::Slider::textBoxOutlineColourId, gridColour);
    s.setTooltip (tip);
    addAndMakeVisible (s);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    l.setFont (laf.font (14.0f));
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
    l.setFont (laf.font (14.0f));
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

    brandArea = r.removeFromBottom (18);
    headerArea = r.removeFromTop (46);
    r.removeFromTop (6);

    if (showZones)
    {
        panelArea = r.removeFromRight (260).toFloat();
        r.removeFromRight (10);
    }
    else
    {
        panelArea = {};
    }

    auto controls = r.removeFromBottom (62);
    r.removeFromBottom (8);

    const int colW = controls.getWidth() / 5;
    auto place = [&] (juce::Label& l, juce::Component& c)
    {
        auto cell = controls.removeFromLeft (colW).reduced (4, 0);
        l.setBounds (cell.removeFromTop (20));
        c.setBounds (cell.removeFromTop (30));
    };
    place (slopeLabel, slopeSlider);
    place (smoothLabel, smoothBox);
    place (rangeLabel, rangeBox);
    place (sensLabel, sensSlider);
    place (fallLabel, fallSlider);

    auto legendRow = r.removeFromTop (28);
    zonesButton.setBounds (legendRow.removeFromRight (112).reduced (0, 1));

    graphArea = r.withTrimmedLeft (42).withTrimmedBottom (40).toFloat();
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

    // ---- legend, status and zoom hint
    {
        const int ly = (int) graphArea.getY() - 26;
        const int lx = (int) graphArea.getX();

        g.setFont (laf.font (15.0f));
        g.setColour (mainColour);
        g.fillRoundedRectangle ((float) lx, (float) ly + 9.0f, 16.0f, 4.0f, 2.0f);
        g.drawText ("This track", lx + 22, ly, 100, 22, juce::Justification::centredLeft);
        g.setColour (sideColour);
        g.fillRoundedRectangle ((float) lx + 130.0f, (float) ly + 9.0f, 16.0f, 4.0f, 2.0f);
        g.drawText ("Sidechain", lx + 152, ly, 96, 22, juce::Justification::centredLeft);

        if (proc.getSidechainPeak() < 0.00003f)
        {
            g.setColour (juce::Colour (0xffff8a65));
            g.setFont (laf.font (14.0f));
            g.drawText ("No sidechain signal - enable it and pick the source track in your DAW",
                        lx + 262, ly, juce::jmax (100, (int) graphArea.getWidth() - 400), 22,
                        juce::Justification::centredLeft);
        }
        else
        {
            const float zoom = (fullHi - fullLo) / span;
            juce::String hint = "Drag up/down: zoom  |  Double-click: reset";
            if (zoom > 1.02f)
                hint = "Zoom " + juce::String (zoom, 1) + "x  |  " + hint;

            g.setColour (textColour);
            g.setFont (laf.font (13.0f));
            g.drawText (hint, (int) graphArea.getRight() - 112 - 440, ly, 436, 22, juce::Justification::centredRight);
        }
    }

    // ---- graph background
    g.setColour (juce::Colour (0xff11171d));
    g.fillRoundedRectangle (graphArea.expanded (0.0f), 4.0f);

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

            if (wantLabel && x - lastLabelX >= 46.0f)
            {
                g.setColour (textColour);
                g.drawText (tickLabel (f), (int) x - 26, (int) graphArea.getBottom() + 2, 52, 16, juce::Justification::centred);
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
        g.drawText (juce::String ((int) db), (int) graphArea.getX() - 40, (int) y - 8, 36, 16,
                    juce::Justification::centredRight);
    }

    // ---- resample the curves every ~2.5 px so they can be drawn as smooth Bezier curves
    const int nSamp = juce::jmax (8, (int) (graphArea.getWidth() / 2.5f));
    std::vector<float> sx ((size_t) nSamp + 1), sa (sx.size()), sb (sx.size()), sm (sx.size()), ss (sx.size());

    for (int j = 0; j <= nSamp; ++j)
    {
        const float frac = (float) j / (float) nSamp;
        const float lg = vLo + frac * span;
        const float fi = (lg - fullLo) / (fullHi - fullLo) * (float) (N - 1);

        sx[(size_t) j] = graphArea.getX() + frac * graphArea.getWidth();
        sa[(size_t) j] = juce::jmax (cubicAt (A, fi), SpectrumEngine::floorDb);
        sb[(size_t) j] = juce::jmax (cubicAt (B, fi), SpectrumEngine::floorDb);
        sm[(size_t) j] = juce::jmin (sa[(size_t) j], sb[(size_t) j]);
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

    g.restoreState();

    // ---- severity strip under the axis labels
    {
        const auto strip = juce::Rectangle<float> (graphArea.getX(), graphArea.getBottom() + 22.0f, graphArea.getWidth(), 10.0f);
        g.setColour (gridColour);
        g.fillRoundedRectangle (strip, 3.0f);

        g.saveState();
        g.reduceClipRegion (strip.toNearestInt());
        g.setGradientFill (severityGradient (1.4f));
        g.fillRect (strip);
        g.restoreState();
    }

    // ---- hover read-out
    if (graphArea.contains (hoverPos))
    {
        const float lg = viewLo + (hoverPos.x - graphArea.getX()) / graphArea.getWidth() * span;
        const int idx = juce::jlimit (0, N - 1, (int) std::round ((lg - fullLo) / (fullHi - fullLo) * (float) (N - 1)));

        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawVerticalLine ((int) hoverPos.x, graphArea.getY(), graphArea.getBottom());

        const auto text = formatFreq (eng.getFrequency (idx))
                          + "   track " + juce::String (A[(size_t) idx], 1)
                          + " dB   sidechain " + juce::String (B[(size_t) idx], 1)
                          + " dB   collision " + juce::String ((int) std::round (S[(size_t) idx] * 100.0f)) + "%";

        auto box = juce::Rectangle<float> (hoverPos.x + 12.0f, hoverPos.y + 12.0f, 430.0f, 24.0f);
        if (box.getRight() > graphArea.getRight())
            box.setX (hoverPos.x - 442.0f);

        g.setColour (juce::Colour (0xe0000000));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (juce::Colours::white);
        g.setFont (laf.font (14.0f));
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
        g.drawText ("OVERLAPS", p.removeFromTop (36).reduced (12, 0).toNearestInt(), juce::Justification::centredLeft);

        const auto& zones = eng.getZones();

        if (zones.empty())
        {
            g.setColour (textColour);
            g.setFont (laf.font (14.0f));
            g.drawFittedText ("No relevant overlaps.\nPlay both tracks.",
                              p.reduced (12, 4).toNearestInt(), juce::Justification::topLeft, 3);
        }

        const char* names[] = { "MILD", "MODERATE", "CRITICAL" };

        for (const auto& z : zones)
        {
            auto row = p.removeFromTop (58).reduced (8, 3);
            const auto col = heat (juce::jmax (z.peak, 0.45f)).withAlpha (1.0f);

            g.setColour (col);
            g.fillRoundedRectangle (row.removeFromLeft (5.0f), 2.0f);
            row.removeFromLeft (8.0f);

            g.setColour (juce::Colours::white);
            g.setFont (laf.font (16.0f, true));
            g.drawText (formatFreq (z.fLo) + " - " + formatFreq (z.fHi),
                        row.removeFromTop (26.0f).toNearestInt(), juce::Justification::centredLeft);

            g.setColour (col);
            g.setFont (laf.font (13.0f));
            g.drawText (juce::String (names[z.level]) + "  |  peak " + formatFreq (z.fPeak),
                        row.toNearestInt(), juce::Justification::centredLeft);
        }
    }

    // ---- header: plugin name (the logo will replace this text)
    g.setColour (juce::Colours::white);
    g.setFont (laf.font (32.0f, true));
    g.drawText ("Roger", headerArea.withWidth (260), juce::Justification::centredLeft);

    // ---- brand
    g.setColour (textColour.withAlpha (0.7f));
    g.setFont (laf.font (13.0f));
    g.drawText ("Roger  -  Roher Audio", brandArea, juce::Justification::centredRight);
}
