#include "PluginEditor.h"

using namespace crayon;

namespace
{
const juce::Colour crayonRed (0xffd8281c);
constexpr float kStartDeg = -135.0f, kEndDeg = 135.0f;
inline float angleOf (float norm) { return juce::degreesToRadians (kStartDeg + (kEndDeg - kStartDeg) * norm); }
inline P onCircle (P c, float r, float a) { return { c.x + r * std::sin (a), c.y - r * std::cos (a) }; }

/** an arc drawn like a crayon: wobbly, with a second thinner pass beside it */
juce::Path crayonArc (P c, float r, float a0, float a1, int seed, float wobble)
{
    juce::Random rnd (seed);
    juce::Path p;
    const int steps = juce::jmax (2, (int) (std::abs (a1 - a0) * r / 5.0f));
    for (int i = 0; i <= steps; ++i)
    {
        const float a = a0 + (a1 - a0) * (float) i / (float) steps;
        const float rr = r + (rnd.nextFloat() - 0.5f) * wobble * 2.0f;
        const auto pt = onCircle (c, rr, a);
        if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
    }
    return p;
}
} // namespace

//==============================================================================
BigKnob::BigKnob (juce::RangedAudioParameter& p)
    : param (p), att (p, [this] (float v) { value = v; repaint(); }, nullptr)
{
    defaultValue = p.convertFrom0to1 (p.getDefaultValue());
    att.sendInitialUpdate();
    setTooltip ("How much noise to remove. 0 = untouched. Drag up/down, mouse wheel, or double-click to reset.");
}

void BigKnob::paint (juce::Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight();
    const P c (w * 0.5f, h * 0.45f);
    const float R = juce::jmin (w, h) * 0.31f;           // the knob
    const float Ra = R * 1.28f;                          // the arc around it
    const float norm = param.convertTo0to1 (value);
    const float a = angleOf (norm);

    // pencil track for the whole range
    g.setColour (ink.withAlpha (0.22f));
    g.strokePath (crayonArc (c, Ra, angleOf (0.0f), angleOf (1.0f), 11, 0.8f), juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // red crayon progress
    if (norm > 0.004f)
    {
        g.setColour (crayonRed.withAlpha (0.9f));
        g.strokePath (crayonArc (c, Ra, angleOf (0.0f), a, 21, 1.2f), juce::PathStrokeType (8.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (crayonRed.withAlpha (0.55f));
        g.strokePath (crayonArc (c, Ra + 2.0f, angleOf (0.0f), a, 22, 1.5f), juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // the knob: a thin black wobbly outline, drawn twice
    scribble (g, wobblyEllipse (juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (c), 31, 2.6f), ink, 3.2f);
    scribble (g, wobblyEllipse (juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (c), 32, 2.6f), ink.withAlpha (0.6f), 1.6f);

    // pointer
    scribble (g, wobblyLine (onCircle (c, R * 0.52f, a), onCircle (c, R * 0.93f, a), 41, 0.8f), ink, 4.6f);

    // the number
    const juce::String num (juce::roundToInt (value));
    const float numH = R * 0.62f;
    const float tw = textWidth (font (numH), num);
    wonkyText (g, num, c.x - 6.0f, c.y - numH * 0.55f + R * 0.12f, numH, ink, 51, true);
    g.setColour (ink.withAlpha (0.75f));
    g.setFont (font (numH * 0.42f));
    g.drawText ("%", juce::Rectangle<float> (24.0f, numH * 0.5f).withCentre ({ c.x - 6.0f + tw * 0.5f + 16.0f, c.y + R * 0.12f - numH * 0.1f }), juce::Justification::centredLeft, false);

    // LESS / MORE under the ends of the arc
    const P le = onCircle (c, Ra, angleOf (0.0f)), me = onCircle (c, Ra, angleOf (1.0f));
    wonkyText (g, "LESS", le.x + 8.0f, le.y + 16.0f, 22.0f, ink, 61, true);
    wonkyText (g, "MORE", me.x - 8.0f, me.y + 16.0f, 22.0f, ink, 62, true);
}

void BigKnob::mouseDown (const juce::MouseEvent&) { dragStart = param.convertTo0to1 (value); att.beginGesture(); }
void BigKnob::mouseDrag (const juce::MouseEvent& e)
{
    const float sensitivity = e.mods.isShiftDown() ? 1200.0f : 260.0f;        // pixels for the full range
    att.setValueAsPartOfGesture (param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, dragStart + (float) (e.getMouseDownY() - e.y) / sensitivity)));
}
void BigKnob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wd)
{
    const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
    att.setValueAsCompleteGesture (param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, param.convertTo0to1 (value) + (wd.deltaY > 0 ? step : -step))));
}

//==============================================================================
MIDClearEditor::MIDClearEditor (MIDClearProcessor& p)
    : AudioProcessorEditor (&p), knob (*p.apvts.getParameter ("amount"))
{
    addAndMakeVisible (knob);
    setSize (380, 440);
}

MIDClearEditor::~MIDClearEditor() {}

void MIDClearEditor::resized() { knob.setBounds (0, 70, getWidth(), getHeight() - 70); }

void MIDClearEditor::paint (juce::Graphics& g)
{
    g.fillAll (paper);
    wonkyText (g, "MIDClear", (float) getWidth() * 0.5f, 18.0f, 46.0f, ink, 7, true);
}
