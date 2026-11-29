#include "PluginEditor.h"

namespace
{
const juce::Colour bgColour { 0xff0f1318 };
const juce::Colour gridColour { 0xff232b33 };
const juce::Colour textColour { 0xff8c99a6 };
const juce::Colour mainColour { 0xff4fc3f7 };  // this track
const juce::Colour sideColour { 0xffe040fb };  // sidechain track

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

float rangeDbFromIndex (int idx)
{
    static constexpr float table[] = { 60.0f, 90.0f, 120.0f };
    return table[juce::jlimit (0, 2, idx)];
}
} // namespace

//==============================================================================
OverlapScopeEditor::OverlapScopeEditor (OverlapScopeProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    addSlider (slopeSlider, slopeLabel, "Pendiente", "slope", slopeAtt);
    addSlider (sensSlider, sensLabel, "Sensibilidad", "sens", sensAtt);
    addSlider (fallSlider, fallLabel, "Caida", "fall", fallAtt);
    addCombo (smoothBox, smoothLabel, "Suavizado", "smooth", {}, smoothAtt);
    addCombo (rangeBox, rangeLabel, "Rango", "range", {}, rangeAtt);

    setResizable (true, true);
    setResizeLimits (800, 450, 1800, 1000);
    setSize (1000, 560);

    lastTick = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (30);
}

OverlapScopeEditor::~OverlapScopeEditor()
{
    stopTimer();
}

void OverlapScopeEditor::addSlider (juce::Slider& s, juce::Label& l, const juce::String& text,
                                    const juce::String& paramId, std::unique_ptr<SliderAttachment>& att)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
    s.setColour (juce::Slider::thumbColourId, mainColour);
    s.setColour (juce::Slider::trackColourId, mainColour.withAlpha (0.5f));
    s.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    s.setColour (juce::Slider::textBoxOutlineColourId, gridColour);
    addAndMakeVisible (s);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    l.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (l);

    att = std::make_unique<SliderAttachment> (proc.apvts, paramId, s);
}

void OverlapScopeEditor::addCombo (juce::ComboBox& c, juce::Label& l, const juce::String& text,
                                   const juce::String& paramId, const juce::StringArray&,
                                   std::unique_ptr<ComboAttachment>& att)
{
    addAndMakeVisible (c);

    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, textColour);
    l.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (l);

    att = std::make_unique<ComboAttachment> (proc.apvts, paramId, c); // fills the items from the parameter
}

void OverlapScopeEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) ((now - lastTick) * 0.001);
    lastTick = now;

    proc.updateAnalysis (dt);
    repaint();
}

void OverlapScopeEditor::resized()
{
    auto r = getLocalBounds().reduced (12);

    panelArea = r.removeFromRight (230).toFloat();
    r.removeFromRight (10);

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

    r.removeFromTop (24); // legend
    graphArea = r.withTrimmedLeft (34).withTrimmedBottom (34).toFloat();
}

void OverlapScopeEditor::mouseMove (const juce::MouseEvent& e)
{
    hoverPos = e.position;
}

void OverlapScopeEditor::mouseExit (const juce::MouseEvent&)
{
    hoverPos = { -1.0f, -1.0f };
}

void OverlapScopeEditor::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);

    const auto& eng = proc.getEngine();
    const auto& A = eng.getMainCurve();
    const auto& B = eng.getSideCurve();
    const auto& S = eng.getSeverity();
    constexpr int N = SpectrumEngine::numPoints;

    const float maxDb = 0.0f;
    const float minDb = -rangeDbFromIndex ((int) proc.apvts.getRawParameterValue ("range")->load());

    auto yOf = [&] (float db) { return graphArea.getY() + graphArea.getHeight() * (maxDb - db) / (maxDb - minDb); };
    auto xOf = [&] (int i) { return graphArea.getX() + graphArea.getWidth() * (float) i / (float) (N - 1); };
    auto xOfFreq = [&] (float f)
    {
        return graphArea.getX() + graphArea.getWidth() * std::log10 (f / SpectrumEngine::minFreq) / 3.0f;
    };

    // ---- legend + status
    {
        auto top = juce::Rectangle<int> ((int) graphArea.getX(), (int) graphArea.getY() - 22, 600, 18);
        g.setFont (13.0f);
        g.setColour (mainColour);
        g.fillRect (top.getX(), top.getY() + 6, 14, 4);
        g.drawText ("Esta pista", top.getX() + 20, top.getY(), 80, 18, juce::Justification::centredLeft);
        g.setColour (sideColour);
        g.fillRect (top.getX() + 110, top.getY() + 6, 14, 4);
        g.drawText ("Sidechain", top.getX() + 130, top.getY(), 80, 18, juce::Justification::centredLeft);

        if (proc.getSidechainPeak() < 0.00003f)
        {
            g.setColour (juce::Colour (0xffff8a65));
            g.drawText ("Sidechain sin senal: activalo y elegi la pista en el host",
                        top.getX() + 230, top.getY(), 380, 18, juce::Justification::centredLeft);
        }
    }

    // ---- grid
    g.setFont (11.0f);
    const float freqTicks[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (float f : freqTicks)
    {
        const float x = xOfFreq (f);
        g.setColour (gridColour);
        g.drawVerticalLine ((int) x, graphArea.getY(), graphArea.getBottom());
        g.setColour (textColour);
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    (int) x - 20, (int) graphArea.getBottom() + 2, 40, 14, juce::Justification::centred);
    }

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
        const float level = juce::jmin (A[(size_t) i], B[(size_t) i]);
        const float sev = S[(size_t) i];

        if (level <= minDb || sev < 0.02f)
            continue;

        const float y = yOf (level);
        g.setColour (heat (sev));
        g.fillRect (xOf (i), y, xOf (i + 1) - xOf (i) + 0.6f, graphArea.getBottom() - y);
    }

    auto drawCurve = [&] (const std::array<float, SpectrumEngine::numPoints>& c, juce::Colour col)
    {
        juce::Path path;
        for (int i = 0; i < N; ++i)
        {
            const float x = xOf (i), y = yOf (c[(size_t) i]);
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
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
        for (int i = 0; i < N - 1; ++i)
        {
            if (S[(size_t) i] < 0.02f)
                continue;
            g.setColour (heat (S[(size_t) i]).withAlpha (0.95f));
            g.fillRect (xOf (i), sy, xOf (i + 1) - xOf (i) + 0.6f, 10.0f);
        }
    }

    // ---- hover read-out
    if (graphArea.contains (hoverPos))
    {
        const int idx = juce::jlimit (0, N - 1, (int) std::round ((hoverPos.x - graphArea.getX()) / graphArea.getWidth() * (float) (N - 1)));
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawVerticalLine ((int) xOf (idx), graphArea.getY(), graphArea.getBottom());

        const auto text = formatFreq (eng.getFrequency (idx))
                          + "   pista " + juce::String (A[(size_t) idx], 1)
                          + " dB   sidechain " + juce::String (B[(size_t) idx], 1)
                          + " dB   colision " + juce::String ((int) std::round (S[(size_t) idx] * 100.0f)) + "%";

        auto box = juce::Rectangle<float> (hoverPos.x + 12.0f, hoverPos.y + 12.0f, 330.0f, 20.0f);
        if (box.getRight() > graphArea.getRight())
            box.setX (hoverPos.x - 342.0f);

        g.setColour (juce::Colour (0xe0000000));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (juce::Colours::white);
        g.setFont (12.0f);
        g.drawText (text, box.toNearestInt(), juce::Justification::centred);
    }

    // ---- zone panel
    {
        auto p = panelArea;
        g.setColour (juce::Colour (0xff151b22));
        g.fillRoundedRectangle (p, 6.0f);

        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText ("SUPERPOSICIONES", p.removeFromTop (30).reduced (12, 0).toNearestInt(), juce::Justification::centredLeft);

        const auto& zones = eng.getZones();

        if (zones.empty())
        {
            g.setColour (textColour);
            g.setFont (12.0f);
            g.drawFittedText ("Sin superposiciones relevantes.\nReproduci ambas pistas.",
                              p.reduced (12, 4).toNearestInt(), juce::Justification::topLeft, 3);
        }

        const char* names[] = { "LEVE", "MODERADA", "CRITICA" };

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
            g.drawText (juce::String (names[z.level]) + "  |  pico " + formatFreq (z.fPeak),
                        row.toNearestInt(), juce::Justification::centredLeft);
        }
    }
}
