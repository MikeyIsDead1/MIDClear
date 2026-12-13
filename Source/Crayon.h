#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

// Shared "child's crayon drawing" helpers (same look as MIDDrum).
namespace crayon
{
inline const juce::Colour paper (0xfff7f0dc);
inline const juce::Colour ink   (0xff2b2622);

inline juce::Font font (float h, bool bold = true)
{
    return juce::Font (juce::FontOptions ("Comic Sans MS", h, bold ? juce::Font::bold : juce::Font::plain));
}

using P = juce::Point<float>;
inline P mid (P a, P b) { return (a + b) * 0.5f; }

/** closed blob with a little jitter, like an ellipse drawn freehand */
inline juce::Path wobblyEllipse (juce::Rectangle<float> r, int seed, float wob = 2.5f)
{
    juce::Random rnd (seed);
    const int n = 26;
    std::vector<P> pts;
    for (int k = 0; k < n; ++k)
    {
        const float a = juce::MathConstants<float>::twoPi * (float) k / (float) n;
        const float rx = r.getWidth() * 0.5f  + (rnd.nextFloat() - 0.5f) * wob * 2.0f;
        const float ry = r.getHeight() * 0.5f + (rnd.nextFloat() - 0.5f) * wob * 2.0f;
        pts.push_back ({ r.getCentreX() + rx * std::cos (a), r.getCentreY() + ry * std::sin (a) });
    }
    juce::Path p;
    p.startNewSubPath (mid (pts.back(), pts.front()));
    for (int k = 0; k < n; ++k)
        p.quadraticTo (pts[(size_t) k], mid (pts[(size_t) k], pts[(size_t) ((k + 1) % n)]));
    p.closeSubPath();
    return p;
}

/** the jittered points along a hand-drawn straight line, from a to b inclusive */
inline std::vector<P> wobblyPoints (P a, P b, int seed, float wob)
{
    juce::Random rnd (seed);
    const float len = a.getDistanceFrom (b);
    const int n = juce::jmax (2, (int) (len / 14.0f));
    const P d = (b - a) / (float) n;
    const P nrm (-d.y, d.x);
    const float nl = juce::jmax (0.001f, std::sqrt (nrm.x * nrm.x + nrm.y * nrm.y));

    std::vector<P> pts;
    pts.push_back (a);
    for (int k = 1; k <= n; ++k)
    {
        P q = a + d * (float) k;
        if (k < n) q += (nrm / nl) * ((rnd.nextFloat() - 0.5f) * wob * 2.0f);
        pts.push_back (q);
    }
    return pts;
}

inline juce::Path wobblyLine (P a, P b, int seed, float wob = 1.6f)
{
    const auto pts = wobblyPoints (a, b, seed, wob);
    juce::Path p;
    p.startNewSubPath (pts.front());
    for (size_t i = 1; i < pts.size(); ++i) p.lineTo (pts[i]);
    return p;
}

/** ONE closed outline (a single sub-path). Four separate edge sub-paths look the same when stroked, but a strict
    renderer (Direct2D on Windows) fills them as zero-area shapes, so fills and clip regions silently vanish. */
inline juce::Path wobblyRect (juce::Rectangle<float> r, int seed, float wob = 1.5f)
{
    juce::Path p;
    bool first = true;
    auto edge = [&] (P a, P b, int s)
    {
        const auto pts = wobblyPoints (a, b, s, wob);
        for (size_t i = first ? 0 : 1; i < pts.size(); ++i)
        {
            if (first) { p.startNewSubPath (pts[i]); first = false; }
            else       p.lineTo (pts[i]);
        }
    };
    edge (r.getTopLeft(), r.getTopRight(), seed);
    edge (r.getTopRight(), r.getBottomRight(), seed + 1);
    edge (r.getBottomRight(), r.getBottomLeft(), seed + 2);
    edge (r.getBottomLeft(), r.getTopLeft(), seed + 3);
    p.closeSubPath();
    return p;
}

inline void scribble (juce::Graphics& g, const juce::Path& p, juce::Colour c, float thick = 3.0f)
{
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void hatch (juce::Graphics& g, const juce::Path& area, juce::Colour c, int seed, float gap = 7.0f)
{
    const auto b = area.getBounds();
    juce::Random rnd (seed);
    g.saveState();
    g.reduceClipRegion (area, juce::AffineTransform());
    g.setColour (c);
    for (float x = b.getX() - b.getHeight(); x < b.getRight(); x += gap)
    {
        const float j = (rnd.nextFloat() - 0.5f) * 3.0f;
        g.drawLine (x + j, b.getBottom() + 2, x + b.getHeight() + j, b.getY() - 2, 2.2f);
    }
    g.restoreState();
}

inline float textWidth (const juce::Font& f, const juce::String& s)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, s, 0.0f, 0.0f);
    return ga.getBoundingBox (0, -1, true).getWidth();
}

/** each letter gets its own little tilt and bounce */
inline void wonkyText (juce::Graphics& g, const juce::String& text, float x, float y, float h,
                       juce::Colour c, int seed, bool centred = false, float maxWidth = 0.0f)
{
    auto measure = [&text] (float height)
    {
        const auto f = font (height);
        float t = 0.0f;
        for (auto ch : text) t += textWidth (f, juce::String::charToString (ch)) + (ch == ' ' ? height * 0.3f : 0.0f);
        return t;
    };
    float total = measure (h);
    if (maxWidth > 0.0f && total > maxWidth) { h *= maxWidth / total; total = measure (h); }

    const auto f = font (h);
    juce::Random rnd (seed);
    if (centred) x -= total * 0.5f;

    g.setFont (f);
    g.setColour (c);
    for (auto ch : text)
    {
        const auto s = juce::String::charToString (ch);
        const float w = textWidth (f, s) + (ch == ' ' ? h * 0.3f : 0.0f);
        const float ang = (rnd.nextFloat() - 0.5f) * 0.3f;
        const float dy = (rnd.nextFloat() - 0.5f) * h * 0.2f;
        g.saveState();
        g.addTransform (juce::AffineTransform::rotation (ang, x + w * 0.5f, y + h * 0.5f));
        g.drawText (s, juce::Rectangle<float> (x - 2.0f, y + dy, w + 4.0f, h), juce::Justification::centred, false);
        g.restoreState();
        x += w;
    }
}

inline int seedOf (const void* p) { return (int) ((juce::int64) p & 0xffff); }
} // namespace crayon
