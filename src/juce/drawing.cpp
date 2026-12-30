/* Calf DSP Library
 * JUCE user interface - drawing helpers
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General
 * Public License along with this program; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA  02110-1301  USA
 */

#include "drawing.h"

using namespace juce;

namespace calf_juce {

////////////////////////////////////////////////////////////////////////////////////////////////////

/// @return total width
static int layout_text(GlyphArrangement &ga, const Font &font, const String &text)
{
    ga.addLineOfText(font, text, 0.f, 0.f);
    const int n = ga.getNumGlyphs();
    std::vector<float> left(n + 1);
    for (int i = 0; i < n; i++)
        left[i] = ga.getGlyph(i).getLeft();
    if (n)
        left[n] = ga.getGlyph(n - 1).getRight();
    int pos = 0;
    for (int i = 0; i < n; i++)
    {
        ga.moveRangeOfGlyphs(i, 1, pos - left[i], 0.f);
        pos += roundToInt(left[i + 1] - left[i]);
    }
    return pos;
}

int text_width(const Font &font, const String &text)
{
    GlyphArrangement ga;
    return layout_text(ga, font, text);
}

int text_height(const Font &font)
{
    return (int)(std::ceil(font.getAscent()) + std::ceil(font.getDescent()));
}

Rectangle<float> text_ink(const Font &font, const String &text)
{
    GlyphArrangement ga;
    layout_text(ga, font, text);
    Path path;
    ga.createPath(path);
    return path.getBounds();
}

void draw_text(Graphics &g, const Font &font, const String &text, float x, float baseline)
{
    GlyphArrangement ga;
    layout_text(ga, font, text);
    ga.draw(g, AffineTransform::translation(x, baseline));
}

void draw_text_top(Graphics &g, const Font &font, const String &text, float x, float top)
{
    draw_text(g, font, text, x, top + std::ceil(font.getAscent()));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void add_arc(Path &path, float cx, float cy, float r, float from, float to, bool start_new)
{
    const float quarter = MathConstants<float>::halfPi;
    path.addCentredArc(cx, cy, r, r, 0.f, from + quarter, to + quarter, start_new);
}

void fill_vertical(Graphics &g, Rectangle<float> rect, std::initializer_list<std::pair<double, Colour>> stops)
{
    ColourGradient grad;
    grad.point1 = rect.getTopLeft();
    grad.point2 = rect.getBottomLeft();
    grad.isRadial = false;
    for (const auto &s : stops)
        grad.addColour(s.first, s.second);
    g.setGradientFill(grad);
    g.fillRect(rect);
}

static void fill_rounded(Graphics &g, Rectangle<float> rect, float radius)
{
    if (radius > 0.f)
        g.fillRoundedRectangle(rect, radius);
    else
        g.fillRect(rect);
}

static float soft_light(float below, float above)
{
    if (above <= 0.5f)
        return below - (1.f - 2.f * above) * below * (1.f - below);
    float d = below <= 0.25f ? ((16.f * below - 12.f) * below + 4.f) * below : std::sqrt(below);
    return below + (2.f * above - 1.f) * (d - below);
}

void fill_bevel(Graphics &g, Rectangle<float> rect, float radius, Colour colour, float bevel)
{
    // The shading is a gradient from white to black, applied twice: in soft light mode, then normally.
    // JUCE doesn't have the soft light mode, but with a solid colour below, the result can be calculated.
    const int steps = 16;
    const float amount = std::abs(bevel);
    ColourGradient grad;
    grad.isRadial = false;
    grad.point1 = bevel >= 0 ? rect.getTopLeft() : rect.getBottomLeft();
    grad.point2 = bevel >= 0 ? rect.getBottomLeft() : rect.getTopLeft();
    for (int i = 0; i <= steps; i++)
    {
        const float pos = i / (float)steps, shade = 1.f - pos, alpha = jmin(1.f, amount * (0.5f + 0.5f * pos));
        auto mix = [=](float c) {
            c = (1.f - alpha) * c + alpha * soft_light(c, shade);
            return (1.f - alpha) * c + alpha * shade;
        };
        grad.addColour(pos, rgba(mix(colour.getFloatRed()), mix(colour.getFloatGreen()), mix(colour.getFloatBlue())));
    }
    g.setGradientFill(grad);
    fill_rounded(g, rect, radius);
}

void draw_bevel(Graphics &g, Rectangle<float> rect, float radius, float bevel)
{
    if (bevel == 0.f)
        return;
    const float amount = std::abs(bevel);
    Point<float> top = rect.getTopLeft(), bottom = rect.getBottomLeft();
    if (bevel < 0)
        std::swap(top, bottom);
    g.setGradientFill(ColourGradient(rgba(1, 1, 1, amount / 2), top, rgba(0, 0, 0, amount), bottom, false));
    fill_rounded(g, rect, radius);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BackgroundLook::BackgroundLook(const Style &style, const std::string &cls)
{
    radius = style.prop((cls + "::border-radius").c_str(), 4.f);
    bevel  = style.prop((cls + "::bevel").c_str(), 0.2f);
    shadow = (int)style.prop((cls + "::shadow").c_str(), 4.f);
    lights = style.prop((cls + "::lights").c_str(), 1.f);
    dull   = style.prop((cls + "::dull").c_str(), 0.25f);
}

/// Gradient between two circles on a vertical axis, which JUCE can't do as its circles are always concentric.
/// The gradient goes from given colour to the same colour with zero alpha.
static void draw_light(Graphics &g, Rectangle<int> area, float cx, float y0, float r0, float y1, float r1, Colour from, Colour to)
{
    if (area.isEmpty())
        return;
    Image image(Image::ARGB, area.getWidth(), area.getHeight(), true, SoftwareImageType());
    {
        Image::BitmapData data(image, Image::BitmapData::writeOnly);
        const float dy = y1 - y0, dr = r1 - r0;
        const float a = dy * dy - dr * dr;
        for (int j = 0; j < area.getHeight(); j++)
        {
            for (int i = 0; i < area.getWidth(); i++)
            {
                // find the largest t for which the point is on a circle with centre and radius interpolated by t
                const float px = area.getX() + i + 0.5f - cx, py = area.getY() + j + 0.5f - y0;
                const float b = py * dy + r0 * dr, c = px * px + py * py - r0 * r0;
                float t;
                if (std::abs(a) < 1e-6f)
                {
                    if (b == 0.f)
                        continue;
                    t = c / (2.f * b);
                }
                else
                {
                    const float disc = b * b - a * c;
                    if (disc < 0.f)
                        continue;
                    const float root = std::sqrt(disc), t1 = (b + root) / a, t2 = (b - root) / a;
                    t = jmax(t1, t2);
                    if (r0 + t * dr < 0.f)
                        t = jmin(t1, t2);
                }
                if (r0 + t * dr < 0.f || t >= 1.f)
                    continue;
                t = jmax(t, 0.f);
                auto mix = [t](float x, float y) { return x + (y - x) * t; };
                data.setPixelColour(i, j, rgba(mix(from.getFloatRed(), to.getFloatRed()),
                    mix(from.getFloatGreen(), to.getFloatGreen()), mix(from.getFloatBlue(), to.getFloatBlue()),
                    mix(from.getFloatAlpha(), 0.f)));
            }
        }
    }
    g.setOpacity(1.f);
    g.drawImageAt(image, area.getX(), area.getY());
}

void display_background(Graphics &g, const Style &style, int sx, int sy, int ox, int oy, const BackgroundLook &look)
{
    if (sx <= 0 || sy <= 0)
        return;
    const float br = look.brightness * 0.5f + 0.5f;
    fill_bevel(g, Rectangle<int>(0, 0, sx + ox * 2, sy + oy * 2).toFloat(), look.radius, style.colour("bg"), look.bevel);

    const Colour base = style.colour("base");
    const float r = base.getFloatRed(), gr = base.getFloatGreen(), b = base.getFloatBlue();
    const Rectangle<float> inner(ox, oy, sx, sy);
    const float l = br * (1.f - 0.25f * look.lights);
    fill_vertical(g, inner, { { 0.0, rgba(r * l, gr * l, b * l) }, { 1.0, rgba(r * br, gr * br, b * br) } });

    if (look.shadow)
    {
        const float side = look.shadow * 0.7f;
        fill_vertical(g, inner.withHeight(look.shadow), { { 0.0, rgba(0, 0, 0, 0.6f) }, { 1.0, rgba(0, 0, 0, 0) } });
        g.setGradientFill(ColourGradient::horizontal(rgba(0, 0, 0, 0.3f), inner.getX(), rgba(0, 0, 0, 0), inner.getX() + side));
        g.fillRect(inner.withWidth(side));
        g.setGradientFill(ColourGradient::horizontal(rgba(0, 0, 0, 0), inner.getRight() - side, rgba(0, 0, 0, 0.3f), inner.getRight()));
        g.fillRect(inner.withLeft(inner.getRight() - side));
    }
    if (look.dull > 0.f)
    {
        ColourGradient grad = ColourGradient::horizontal(rgba(0, 0, 0, look.dull), inner.getX(), rgba(0, 0, 0, look.dull), inner.getRight());
        grad.addColour(0.5, rgba(0, 0, 0, 0));
        g.setGradientFill(grad);
        g.fillRect(inner);
    }
    if (look.lights > 0.f)
    {
        int div = 1;
        while (sx / div > 300)
            div++;
        const float w = sx / (float)div;
        const Colour from = rgba(jmin(1.f, r * 1.8f), jmin(1.f, gr * 1.8f), jmin(1.f, b * 1.8f), look.lights);
        for (int i = 0; i < div; i++)
        {
            const float cx = ox + w * i + w / 2.f;
            draw_light(g, inner.toNearestInt(), cx, oy, 1.f, jmin(w / 2.f + oy, oy + sy * 0.25f) - 1.f, w / 2.f, from, base);
            draw_light(g, inner.toNearestInt(), cx, oy + sy, 1.f, jmax(sy - w / 2.f + oy, oy + sy * 0.75f) + 1.f, w / 2.f, from, base);
        }
    }
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void Layer::create(int width, int height, float _scale)
{
    scale = _scale;
    image = Image(Image::ARGB, jmax(1, roundToInt(width * scale)), jmax(1, roundToInt(height * scale)), true, SoftwareImageType());
}

void Layer::clear()
{
    image.clear(image.getBounds());
}

void Layer::draw(Graphics &g, int x, int y, float opacity) const
{
    g.setOpacity(opacity);
    if (scale == 1.f)
        g.drawImageAt(image, x, y);
    else
        g.drawImageTransformed(image, AffineTransform::scale(1.f / scale).translated((float)x, (float)y));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void PlotContext::set_dash(const double *dash, int length)
{
    dashes.clearQuick();
    for (int i = 0; i < length; i++)
        dashes.add((float)dash[i]);
    // an odd number of lengths is used twice, to alternate between dashes and gaps
    if (length & 1)
        dashes.addArray(Array<float>(dashes));
}

void PlotContext::draw_label(const char *label, float x, float y, int pos, float margin, float)
{
    const Font font = sans_font(9.f);
    const String text = String::fromUTF8(label);
    const Rectangle<float> ink = text_ink(font, text);
    switch (pos)
    {
        case 0: default: x -= ink.getWidth() / 2; y -= margin; break;           // top
        case 1: x += margin; y += 2; break;                                     // right
        case 2: x -= ink.getWidth() / 2; y += margin + ink.getHeight(); break;  // bottom
        case 3: x -= margin + ink.getWidth(); y += 2; break;                    // left
    }
    g->setColour(colour);
    draw_text(*g, font, text, x, y);
}

void PlotContext::stroke(const Path &path)
{
    g->setColour(colour);
    const PathStrokeType type(line_width, PathStrokeType::mitered);
    if (dashes.isEmpty())
        g->strokePath(path, type);
    else
    {
        Path dashed;
        type.createDashedStroke(dashed, path, dashes.getRawDataPointer(), dashes.size());
        g->fillPath(dashed);
    }
}

void PlotContext::fill(const Path &path)
{
    g->setColour(colour);
    g->fillPath(path);
}

};
