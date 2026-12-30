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

#ifndef CALF_JUCE_DRAWING_H
#define CALF_JUCE_DRAWING_H

#include "style.h"
#include <calf/giface.h>

namespace calf_juce {

inline juce::Colour rgba(float r, float g, float b, float a = 1.f)
{
    return juce::Colour::fromFloatRGBA(r, g, b, a);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Text. Glyph advances are rounded to whole pixels, like Pango and cairo do.

int text_width(const juce::Font &font, const juce::String &text);
int text_height(const juce::Font &font);
/// Bounds of the visible part of the text, relative to its origin on the baseline
juce::Rectangle<float> text_ink(const juce::Font &font, const juce::String &text);
void draw_text(juce::Graphics &g, const juce::Font &font, const juce::String &text, float x, float baseline);
/// Same as above, but relative to the top left corner of the text
void draw_text_top(juce::Graphics &g, const juce::Font &font, const juce::String &text, float x, float top);

////////////////////////////////////////////////////////////////////////////////////////////////////
// Shapes

/// Add an arc to a path; angles in radians, clockwise from 3 o'clock
void add_arc(juce::Path &path, float cx, float cy, float r, float from, float to, bool start_new = true);
void fill_vertical(juce::Graphics &g, juce::Rectangle<float> rect, std::initializer_list<std::pair<double, juce::Colour>> stops);
/// Fill a rounded rectangle with a solid colour, and shade it to look convex (bevel > 0) or concave (bevel < 0)
void fill_bevel(juce::Graphics &g, juce::Rectangle<float> rect, float radius, juce::Colour colour, float bevel);
/// Just the shading, for use on top of an arbitrary background
void draw_bevel(juce::Graphics &g, juce::Rectangle<float> rect, float radius, float bevel);

struct BackgroundLook
{
    float radius = 0.f, bevel = 0.2f, brightness = 1.f;
    int shadow = 7;
    float lights = 0.9f, dull = 0.15f;
    BackgroundLook() {}
    /// Read from properties of a widget class, like CalfLineGraph
    BackgroundLook(const Style &style, const std::string &cls);
};
/// The illuminated display with a frame around it. sx, sy is the size of the inside, ox, oy - of the frame.
void display_background(juce::Graphics &g, const Style &style, int sx, int sy, int ox, int oy, const BackgroundLook &look);

////////////////////////////////////////////////////////////////////////////////////////////////////

/// An off-screen image, with resolution matching the screen
class Layer
{
    juce::Image image;
    float scale = 1.f;
public:
    void create(int width, int height, float _scale);
    bool valid() const { return image.isValid(); }
    void reset() { image = juce::Image(); }
    void clear();
    /// Pass the result to juce::Graphics constructor, then call prepare
    juce::Image &target() { return image; }
    void prepare(juce::Graphics &g) const { g.addTransform(juce::AffineTransform::scale(scale)); }
    void draw(juce::Graphics &g, int x = 0, int y = 0, float opacity = 1.f) const;
};

/// Drawing on a layer
struct LayerGraphics
{
    juce::Graphics g;
    explicit LayerGraphics(Layer &layer) : g(layer.target()) { layer.prepare(g); }
};

/// Implementation of drawing state functions that plugins use to choose looks of their graphs
struct PlotContext: public calf_plugins::cairo_iface
{
    juce::Graphics *g = nullptr;
    juce::Colour colour;
    float line_width = 1.f;
    juce::Array<float> dashes;

    void set_source_rgba(float r, float g, float b, float a = 1.f) override { colour = rgba(r, g, b, a); }
    void set_line_width(float width) override { line_width = width; }
    void set_dash(const double *dash, int length) override;
    void draw_label(const char *label, float x, float y, int pos, float margin, float align) override;

    void stroke(const juce::Path &path);
    void fill(const juce::Path &path);
};

};

#endif
