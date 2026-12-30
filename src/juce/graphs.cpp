/* Calf DSP Library
 * JUCE user interface - graphs and other displays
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

#include "gui.h"
#include <calf/primitives.h>
#include <cmath>

using namespace juce;
using namespace calf_plugins;

namespace calf_juce {

static const float pi = MathConstants<float>::pi;

/// Base for all displays with the illuminated background
struct Display: public Widget
{
    const Style *style = nullptr;
    int pad_x = 0, pad_y = 0;
    /// Size of the display without the frame
    int size_x = 0, size_y = 0;

    void create() override
    {
        style = &gui->theme().style("calf-display");
        pad_x = style->xthickness;
        pad_y = style->ythickness;
    }
    void resized() override
    {
        size_x = jmax(0, getWidth() - 2 * pad_x);
        size_y = jmax(0, getHeight() - 2 * pad_y);
    }
    bool ready() const { return isShowing() && size_x > 0 && size_y > 0; }
    float screen_scale() const
    {
        const ComponentPeer *peer = getPeer();
        return getApproximateScaleFactorForComponent(this) * (peer ? (float)peer->getPlatformScaleFactor() : 1.f);
    }
    static Rectangle<int> square(Rectangle<int> area)
    {
        const int size = jmin(area.getWidth(), area.getHeight());
        return Rectangle<int>(area.getX() + (area.getWidth() - size) / 2, area.getY() + (area.getHeight() - size) / 2, size, size);
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// A point on the graph that can be dragged to change frequency, gain and one more parameter
struct Handle
{
    int dimensions = 1, style = 0;
    int param_x = -1, param_y = -1, param_z = -1, param_active = -1;
    double x = -1., y = -1., z = 0.;
    float left_bound = 0.f, right_bound = 1.f;
    bool active = true;
    String label;
};

struct LineGraph: public Display
{
    enum { handle_width = 20 };

    const line_graph_iface *source = nullptr;
    float fade = 1.f, zoom = 1.f, offset = 0.f, min_handle_distance = 0.01f;
    int param_zoom = -1, param_offset = -1;
    bool square_shape = false, use_crosshairs = false, enforce_handle_order = false, refresh = false;
    std::vector<Handle> handles;

    // background: just the empty display
    // grid: background with the static part of the grid
    // cache: grid with static curves and dots
    // moving: slowly moving graphics, like spectrograms; the contents are copied between them with an offset
    // realtime: everything put together
    Layer background, grid, cache, moving[2], realtime;
    int moving_index = 0, generation = 0;
    unsigned int layers = 0;
    bool force_cache = true, force_redraw = false, recreate = true;

    bool crosshairs_active = false;
    Point<float> mouse{ -1.f, -1.f };
    int grabbed = -1, hovered = -1;

    static float freq_to_pos(float freq) { return std::log(freq / 20.0) / std::log(1000.0); }
    static float pos_to_freq(float pos) { return 20.f * std::pow(10.f, pos * 3.f); }
    float gain_to_pos(float gain) const { return 0.5f - dB_grid(gain, 128 * zoom, offset) / 2.f; }
    float pos_to_gain(float pos) const { return std::pow(128.f * zoom, (0.5f - pos) * 2.f - offset); }

    void create() override
    {
        Display::create();
        source = gui->plugin->get_line_graph_iface();
        fade = get_float("fade", 1.f);
        square_shape = get_int("square", 0) != 0;
        use_crosshairs = get_int("crosshairs", 0) != 0;
        enforce_handle_order = get_int("enforce-handle-order", 0) != 0;
        min_handle_distance = get_float("min-handle-distance", 0.01f);
        refresh = get_int("refresh", 0) != 0;
        if (has("zoom"))
            param_zoom = gui->param_by_name(get("zoom"));
        if (has("offset"))
            param_offset = gui->param_by_name(get("offset"));

        const int count = get_int("freqhandles", 0);
        for (int i = 1; i <= count; i++)
        {
            auto name = [i](const char *prefix, const char *suffix = "") { return prefix + std::to_string(i) + suffix; };
            auto param = [&](const std::string &attr) {
                return get(attr.c_str()).empty() ? -1 : gui->param_by_name(get(attr.c_str()));
            };
            Handle h;
            h.param_x = param(name("handle", "-x"));
            if (h.param_x < 0)
                break;
            h.param_y = param(name("handle", "-y"));
            h.param_z = param(name("handle", "-z"));
            h.param_active = param(name("active"));
            h.label = String::fromUTF8(get(name("label").c_str()).c_str());
            h.style = get_int(name("style").c_str(), 0);
            // there's no gain in lowpass and highpass filters
            h.dimensions = h.param_y >= 0 && h.style != 1 && h.style != 4 ? 2 : 1;
            handles.push_back(h);
        }
    }

    Size request() override { return Size{ get_int("width", 40), get_int("height", 40) }; }
    void place(Rectangle<int> area) override { setBounds(square_shape ? square(area) : area); }
    int entry_param() const override { return hovered >= 0 ? handles[hovered].param_x : -1; }

    void resized() override
    {
        Display::resized();
        recreate = true;
    }

    void on_idle() override
    {
        if (refresh || recreate)
            set();
    }

    ////////////////////////////////////////////////////////////////////////////////////////////////
    // Drawing on the layers

    struct Pen: public PlotContext
    {
        LayerGraphics layer_graphics;
        Pen(LineGraph &graph, Layer &layer)
        : layer_graphics(layer)
        {
            g = &layer_graphics.g;
            size_x = graph.size_x;
            size_y = graph.size_y;
            pad_x = graph.pad_x;
            pad_y = graph.pad_y;
            g->reduceClipRegion(pad_x, pad_y, size_x, size_y);
        }
        void reset(Colour c, float width)
        {
            colour = c;
            line_width = width;
        }
    };

    float value_to_y(float value) const { return pad_y + size_y / 2 - (size_y / 2 - 1) * value; }

    void draw_gridline(Pen &pen, const std::string &legend, bool vertical, float pos)
    {
        const Font font = sans_font(9.f);
        const String text = String::fromUTF8(legend.c_str());
        const Rectangle<float> ink = legend.empty() ? Rectangle<float>() : text_ink(font, text);
        const float space = legend.empty() ? 0.f : (vertical ? ink.getHeight() : ink.getWidth()) + 5;
        Path path;
        Point<float> text_pos;
        if (vertical)
        {
            const float x = std::floor(pad_x + pos * size_x) + 0.5f;
            path.startNewSubPath(x, pad_y);
            path.lineTo(x, pad_y + size_y - space);
            text_pos = { x - (ink.getX() + ink.getWidth() / 2), (float)pad_y + size_y - 2 };
        }
        else
        {
            const float y = std::floor(value_to_y(pos)) + 0.5f;
            path.startNewSubPath(pad_x, y);
            path.lineTo(pad_x + size_x - space, y);
            text_pos = { pad_x + size_x - 4 - ink.getWidth(), y + ink.getHeight() / 2 - 2 };
        }
        pen.stroke(path);
        if (!legend.empty())
        {
            pen.g->setColour(rgba(0, 0, 0, 0.5f));
            draw_text(*pen.g, font, text, text_pos.x, text_pos.y);
        }
    }

    /// Curves can have gaps in data, marked as infinity, which are filled with straight lines
    static bool has_value(const std::vector<float> &data, int i, int last)
    {
        return i && (std::isfinite(data[i]) || i == last);
    }

    void draw_graph(Pen &pen, const std::vector<float> &data, int mode)
    {
        const int last = size_x - 1;
        Path path;
        if (mode < 2 || mode > 5)
        {
            path.startNewSubPath(pad_x, value_to_y(std::isfinite(data[0]) ? data[0] : 0.f));
            for (int i = 1; i < size_x; i++)
                if (std::isfinite(data[i]))
                    path.lineTo(pad_x + i, value_to_y(data[i]));
            if (mode != 1)
            {
                pen.stroke(path);
                return;
            }
            path.lineTo(size_x + 2 * pad_x, size_y + 2 * pad_y);
            path.lineTo(0, size_y + 2 * pad_y);
            path.closeSubPath();
            pen.fill(path);
            return;
        }
        int start = 0;
        for (int i = 0; i < size_x; i++)
        {
            if (!has_value(data, i, last))
                continue;
            const float value = std::isfinite(data[i]) ? data[i] : 0.f, y = (int)value_to_y(value), middle = pad_y + size_y / 2;
            float top = 0, bottom = 0;
            switch (mode)
            {
                case 2: top = y; bottom = pad_y + size_y; break;            // bars from the bottom
                case 3: top = y - 1; bottom = y + 1; break;                 // just the ends of these bars
                case 4: top = middle; bottom = middle - value * (size_y / 2); break;    // bars from the middle
                case 5:                                                     // bars from the line for the value of 1
                    top = middle - size_y * offset / 2;
                    bottom = top - value * (size_y / 2) + size_y * offset / 2;
                    break;
            }
            path.addRectangle(Rectangle<float>::leftTopRightBottom(pad_x + start, jmin(top, bottom), pad_x + i, jmax(top, bottom)));
            start = i;
        }
        pen.fill(path);
    }

    void draw_moving(Pen &pen, const std::vector<float> &data, int direction, int pos, uint32_t color)
    {
        const bool horizontal = direction == LG_MOVING_UP || direction == LG_MOVING_DOWN;
        const int count = horizontal ? size_x : size_y;
        int start = 0;
        for (int i = 1; i < count; i++)
        {
            if (!std::isfinite(data[i]))
                continue;
            const Colour c((uint8)(color >> 24), (uint8)(color >> 16), (uint8)(color >> 8), (uint8)color);
            pen.g->setColour(c.withAlpha(jlimit(0.f, 1.f, (data[i] + 1) / 1.4f * c.getFloatAlpha())));
            const int length = i - start;
            switch (direction)
            {
                case LG_MOVING_RIGHT: pen.g->fillRect(pad_x + pos, pad_y + start, 1, length); break;
                case LG_MOVING_UP:    pen.g->fillRect(pad_x + start, pad_y + size_y - 1 - pos, length, 1); break;
                case LG_MOVING_DOWN:  pen.g->fillRect(pad_x + start, pad_y + pos, length, 1); break;
                default:              pen.g->fillRect(pad_x + size_x - 1 - pos, pad_y + start, 1, length); break;
            }
            start = i;
        }
    }

    void create_layers()
    {
        const float scale = screen_scale();
        const int w = getWidth(), h = getHeight();
        for (Layer *l : { &background, &grid, &cache, &moving[0], &moving[1], &realtime })
            l->create(w, h, scale);
        {
            LayerGraphics on_background(background);
            Graphics &g = on_background.g;
            display_background(g, *style, size_x, size_y, pad_x, pad_y, BackgroundLook(*style, "CalfLineGraph"));
        }
        for (Layer *l : { &grid, &cache, &realtime })
        {
            LayerGraphics on_layer(*l);
            Graphics &g = on_layer.g;
            background.draw(g);
        }
        force_cache = true;
    }

    /// Bring layers up to date
    void render()
    {
        if (recreate)
            create_layers();
        if (recreate || force_redraw)
        {
            generation = 0;
            source->get_layers(param_no, generation, layers);
        }
        if (layers)
        {
            bool cache_drawn = false, grid_drawn = false, realtime_drawn = false;
            // the first phase is for static elements, the second one for those that change all the time
            const bool cache_phase = force_cache || force_redraw || (layers & (LG_CACHE_GRID | LG_CACHE_GRAPH | LG_CACHE_DOT));
            for (int phase = cache_phase ? 0 : 1; phase < 2; phase++)
            {
                render_phase(phase, cache_drawn, grid_drawn, realtime_drawn);
                if (!phase && !(layers & (LG_REALTIME_GRID | LG_REALTIME_GRAPH | LG_REALTIME_DOT)))
                    break;
            }
        }
        force_cache = force_redraw = recreate = false;
        layers = 0;
        generation++;
    }

    void copy_faded(Pen &pen, const Layer &source_layer)
    {
        // traces of the previous frames remain visible when fade is used
        source_layer.draw(*pen.g, 0, 0, force_cache || fade >= 1.f ? 1.f : fade * 0.35f + 0.05f);
    }

    void render_phase(int phase, bool &cache_drawn, bool &grid_drawn, bool &realtime_drawn)
    {
        auto wanted = [&](unsigned int cached, unsigned int live) { return (layers & (phase ? live : cached)) != 0; };
        std::vector<float> data(2 * jmax(size_x, size_y) + 2);

        if (wanted(LG_CACHE_GRID, LG_REALTIME_GRID))
        {
            Pen pen(*this, phase ? realtime : grid);
            if (!phase)
            {
                background.draw(*pen.g);
                grid_drawn = true;
            }
            for (int a = 0;; a++)
            {
                std::string legend;
                float pos = 0;
                bool vertical = false;
                pen.reset(rgba(0.15f, 0.2f, 0, 0.66f), 1.f);
                if (!source->get_gridline(param_no, a, phase, pos, vertical, legend, &pen))
                    break;
                draw_gridline(pen, legend, vertical, pos);
            }
        }

        Pen pen(*this, phase ? realtime : cache);
        auto start_from_grid = [&] {
            grid.draw(*pen.g);
            cache_drawn = true;
        };
        if (!phase && grid_drawn)
            start_from_grid();

        if (wanted(LG_CACHE_GRAPH, LG_REALTIME_GRAPH))
        {
            if (!phase)
                start_from_grid();
            else if (!realtime_drawn)
            {
                copy_faded(pen, cache);
                realtime_drawn = true;
            }
            for (int a = 0;; a++)
            {
                int mode = 0;
                pen.reset(rgba(0.15f, 0.2f, 0, 0.8f), 1.5f);
                if (!source->get_graph(param_no, a, phase, data.data(), size_x, &pen, &mode))
                    break;
                draw_graph(pen, data, mode);
            }
        }

        if (wanted(LG_CACHE_MOVING, LG_REALTIME_MOVING))
        {
            if (!phase && !cache_drawn)
                start_from_grid();
            else if (phase && !realtime_drawn)
            {
                cache.draw(*pen.g);
                realtime_drawn = true;
            }
            Layer &current = moving[moving_index], &previous = moving[!moving_index];
            current.clear();
            {
                Pen moving_pen(*this, current);
                int direction = LG_MOVING_LEFT, shift = 1;
                for (int a = 0;; a++)
                {
                    int pos = a;
                    uint32_t color = 0x596633ff;
                    if (!source->get_moving(param_no, a, direction, data.data(), size_x, size_y, pos, color))
                        break;
                    draw_moving(moving_pen, data, direction, pos, color);
                    shift += pos;
                }
                switch (direction)
                {
                    case LG_MOVING_RIGHT: previous.draw(*moving_pen.g, shift, 0); break;
                    case LG_MOVING_UP:    previous.draw(*moving_pen.g, 0, -shift); break;
                    case LG_MOVING_DOWN:  previous.draw(*moving_pen.g, 0, shift); break;
                    default:              previous.draw(*moving_pen.g, -shift, 0); break;
                }
            }
            current.draw(*pen.g);
            moving_index = !moving_index;
        }

        if (wanted(LG_CACHE_DOT, LG_REALTIME_DOT))
        {
            if (!phase && !cache_drawn)
                start_from_grid();
            if (phase && !realtime_drawn)
            {
                copy_faded(pen, cache);
                realtime_drawn = true;
            }
            for (int a = 0;; a++)
            {
                float x = 0, y = 0;
                int size = 3;
                pen.reset(rgba(0.15f, 0.2f, 0, 1), 0.f);
                if (!source->get_dot(param_no, a, phase, x, y, size, &pen))
                    break;
                Path dot;
                dot.addEllipse(pad_x + x * size_x - size, value_to_y(y) - size, 2 * size, 2 * size);
                pen.fill(dot);
            }
        }

        if (!phase && (cache_drawn || grid_drawn))
        {
            Pen live(*this, realtime);
            copy_faded(live, cache_drawn ? cache : grid);
            realtime_drawn = true;
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////////////////
    // Handles and crosshairs, drawn on top of the layers

    /// Draw text with a piece of the background below, so that it stays readable
    void draw_label(Graphics &g, const String &label, int x, int y, float opacity, bool centred)
    {
        if (label.isEmpty())
            return;
        const Font font = sans_font(10.f);
        const int margin = 8, pad = 2;
        const Rectangle<float> line = text_ink(font, String::fromUTF8("\xe2\x8e\xaa" "a"));
        StringArray lines;
        lines.addLines(label);
        lines.removeEmptyStrings();
        float top = centred ? y - (label.retainCharacters("\n").length() + 1) * (line.getHeight() + pad * 2) / 2.f : y;
        for (auto &l : lines)
        {
            const float w = text_ink(font, l).getWidth();
            {
                Graphics::ScopedSaveState save(g);
                g.reduceClipRegion(Rectangle<float>(x - margin - w - 2 * pad, top, w + 2 * pad, line.getHeight() + pad).getSmallestIntegerContainer());
                background.draw(g, 0, 0, opacity);
            }
            g.setColour(rgba(0, 0, 0, 0.5f));
            draw_text(g, font, l, x - margin - w - pad, top + pad / 2 - line.getY());
            top += line.getHeight() + pad;
        }
    }

    /// Four lines around the point, optionally fading out towards the edges
    void draw_cross(Graphics &g, int x, int y, int mask, float alpha, bool gradient)
    {
        const float px = pad_x + x, py = pad_y + y, right = pad_x + size_x, bottom = pad_y + size_y;
        const Colour strong = rgba(0, 0, 0, alpha), weak = gradient ? rgba(0, 0, 0, 0) : strong;
        auto line = [&](Rectangle<float> r, Point<float> from, Point<float> to) {
            if (r.isEmpty())
                return;
            g.setGradientFill(ColourGradient(strong, from, weak, to, false));
            g.fillRect(r);
        };
        const Point<float> centre(px, py);
        line(Rectangle<float>::leftTopRightBottom(px, pad_y, px + 1, py - mask), centre, { px, (float)pad_y });
        line(Rectangle<float>::leftTopRightBottom(px + mask, py, right, py + 1), centre, { right, py });
        line(Rectangle<float>::leftTopRightBottom(px, py + mask, px + 1, bottom), centre, { px, bottom });
        line(Rectangle<float>::leftTopRightBottom(pad_x, py, px - mask, py + 1), centre, { (float)pad_x, py });
    }

    void draw_handle(Graphics &g, const Handle &h, bool hover)
    {
        const int x = roundToInt(h.x * size_x), y = h.dimensions >= 2 ? roundToInt(h.y * size_y) : 0;
        const float alpha = hover ? 0.3f : 0.1f, q = hover && h.param_z >= 0 ? props(h.param_z).from_01(h.z) : 0.f;
        const int details = hover ? 1 : 0;
        String label = String::fromUTF8(frequency_crosshair_label(x, y, size_x, size_y, q, h.dimensions >= 2, details, details, details, zoom * 128, 0).c_str());
        if (h.label.isNotEmpty())
            label = h.label + "\n" + label;

        if (h.dimensions >= 2)
        {
            const int mask = 30 - std::log10(1 + h.z * 9) * 30 + handle_width / 2.f;
            const Point<float> centre(pad_x + x, pad_y + y);
            auto circle = [&](float r) { g.fillEllipse(Rectangle<float>(2 * r, 2 * r).withCentre(centre)); };
            g.setColour(rgba(0, 0, 0, alpha));
            circle(mask);
            if (!hover)
            {
                g.setColour(rgba(0, 0, 0, 0.2f));
                circle(handle_width / 2.f);
            }
            draw_cross(g, x, y, mask, alpha, !hover);
            draw_label(g, label, x - mask, y, hover ? 0.8f : 0.5f, true);
            return;
        }

        const float left = pad_x, px = pad_x + x, right = pad_x + size_x, top = pad_y, bottom = pad_y + size_y;
        g.setColour(rgba(0, 0, 0, hover ? 0.7f : 0.5f));
        g.fillRect(Rectangle<float>(px, top, 1, size_y));
        auto shade = [&](float from, float to, float amount) {
            // darkest in the middle
            if (to > from)
                fill_vertical(g, Rectangle<float>(from, top, to - from, size_y), { { 0.0, rgba(0, 0, 0, 0) }, { 0.5, rgba(0, 0, 0, amount) }, { 1.0, rgba(0, 0, 0, 0) } });
        };
        switch (h.style)
        {
            case 1: // highpass
                g.setGradientFill(ColourGradient::horizontal(rgba(0, 0, 0, 0), left, rgba(0, 0, 0, alpha), px));
                g.fillRect(Rectangle<float>::leftTopRightBottom(left, top, jmax(left, px - 1), bottom));
                break;
            case 2: // low shelf
                shade(left, px - 1, alpha * 1.5f);
                break;
            case 3: // high shelf
                shade(px + 2, right, alpha * 1.5f);
                break;
            case 4: // lowpass
                g.setGradientFill(ColourGradient::horizontal(rgba(0, 0, 0, alpha), px, rgba(0, 0, 0, 0), right));
                g.fillRect(Rectangle<float>::leftTopRightBottom(jmin(right, px + 2), top, right, bottom));
                break;
            default: // peaks
                shade(px - 7, px - 1, alpha);
                shade(px + 2, px + 8, alpha);
                break;
        }
        draw_label(g, label, x, pad_y + 2, hover ? 0.8f : 0.5f, false);
    }

    void paint(Graphics &g) override
    {
        if (!source || !realtime.valid())
            return;
        realtime.draw(g);
        g.reduceClipRegion(pad_x, pad_y, size_x, size_y);
        for (int i = 0; i < (int)handles.size(); i++)
            if (handles[i].active && handles[i].x >= 0. && handles[i].x <= 1.)
                draw_handle(g, handles[i], i == hovered);
        if (use_crosshairs && crosshairs_active && mouse.x > 0 && mouse.y > 0 && grabbed < 0)
        {
            const int x = (int)mouse.x - pad_x, y = (int)mouse.y - pad_y;
            // dim everything to make crosshairs more visible
            background.draw(g, 0, 0, 0.5f);
            draw_cross(g, x, y, 5, 0.5f, false);
            draw_label(g, String::fromUTF8(source->get_crosshair_label(x, y, size_x, size_y, 0, 1, 1, 1, 1).c_str()), x - 5, y, 0.5f, true);
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////////////////

    void set() override
    {
        if (!source || !ready())
            return;
        bool changed = recreate;
        auto update = [&](int param, float &value) {
            if (param < 0 || param_value(param) == value)
                return;
            value = param_value(param);
            changed = force_redraw = true;
        };
        update(param_zoom, zoom);
        update(param_offset, offset);
        for (Handle &h : handles)
        {
            const Handle old = h;
            // while dragging, the position is not affected by rounding of parameter values
            if (grabbed < 0 || &h != &handles[grabbed])
            {
                h.x = freq_to_pos(param_value(h.param_x));
                if (h.dimensions >= 2)
                    h.y = gain_to_pos(param_value(h.param_y));
            }
            if (h.param_z >= 0)
                h.z = jlimit(0., 1., (double)props(h.param_z).to_01(param_value(h.param_z)));
            h.active = h.param_active < 0 || param_value(h.param_active) != 0.f;
            changed |= h.x != old.x || h.y != old.y || h.z != old.z || h.active != old.active;
        }
        update_graph(changed);
    }

    void update_graph(bool force)
    {
        if (!source || !ready())
            return;
        layers = 0;
        if (source->get_layers(param_no, generation, layers) || force)
        {
            render();
            repaint();
        }
    }

    int find_handle(Point<float> pos) const
    {
        for (int i = 0; i < (int)handles.size(); i++)
        {
            const Handle &h = handles[i];
            if (!h.active)
                continue;
            const float dx = pos.x - (pad_x + h.x * size_x), dy = h.dimensions >= 2 ? pos.y - (pad_y + h.y * size_y) : 0.f;
            if (std::hypot(dx, dy) <= handle_width / 2.f)
                return i;
        }
        return -1;
    }

    void set_hovered(int handle)
    {
        if (hovered == handle)
            return;
        hovered = handle;
        setMouseCursor(hovered >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::NormalCursor);
        repaint();
    }

    void mouseMove(const MouseEvent &e) override
    {
        mouse = e.position;
        set_hovered(find_handle(mouse));
        if (use_crosshairs && crosshairs_active)
            repaint();
    }

    void mouseExit(const MouseEvent &) override
    {
        mouse = { -1.f, -1.f };
        if (grabbed < 0)
            set_hovered(-1);
        repaint();
    }

    void mouseDown(const MouseEvent &e) override
    {
        mouse = e.position;
        set_hovered(find_handle(mouse));
        Widget::mouseDown(e);
        if (!e.mods.isLeftButtonDown())
            return;
        grabbed = hovered;
        if (grabbed < 0)
        {
            crosshairs_active = !crosshairs_active;
            repaint();
            return;
        }
        Handle &h = handles[grabbed];
        h.left_bound = 0.f;
        h.right_bound = 1.f;
        if (h.dimensions > 1 || !enforce_handle_order)
            return;
        for (int i = 0; i < (int)handles.size(); i++)
        {
            const Handle &other = handles[i];
            if (!other.active || other.dimensions > 1)
                continue;
            if (i < grabbed)
                h.left_bound = other.x + min_handle_distance;
            else if (i > grabbed)
            {
                h.right_bound = other.x - min_handle_distance;
                break;
            }
        }
    }

    void mouseDrag(const MouseEvent &e) override
    {
        mouse = e.position;
        if (grabbed < 0 || !size_x || !size_y)
        {
            repaint();
            return;
        }
        Handle &h = handles[grabbed];
        h.x = jmax(h.left_bound, jmin(h.right_bound, (mouse.x - pad_x) / size_x));
        if (h.dimensions >= 2)
        {
            h.y = jlimit(0.f, 1.f, (mouse.y - pad_y) / size_y);
            gui->set_param_value(h.param_y, pos_to_gain(h.y));
        }
        gui->set_param_value(h.param_x, pos_to_freq(h.x));
        update_graph(true);
    }

    void mouseUp(const MouseEvent &) override
    {
        grabbed = -1;
        set();
    }

    void mouseDoubleClick(const MouseEvent &e) override
    {
        const int i = find_handle(e.position);
        if (i < 0)
            return;
        const Handle h = handles[i];
        grabbed = -1;
        if (h.dimensions >= 2)
            gui->set_param_value(h.param_y, props(h.param_y).def_value);
        gui->set_param_value(h.param_x, props(h.param_x).def_value);
        set();
    }

    void mouseWheelMove(const MouseEvent &e, const MouseWheelDetails &wheel) override
    {
        const int i = find_handle(e.position);
        if (i < 0 || handles[i].param_z < 0 || wheel.deltaY == 0.f || wheel.isInertial)
            return;
        Handle &h = handles[i];
        h.z = jlimit(0., 1., h.z + ((wheel.deltaY > 0) != wheel.isReversed ? 0.05 : -0.05));
        gui->set_param_value(h.param_z, props(h.param_z).from_01(h.z));
        set();
        repaint();
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct PhaseGraph: public Display
{
    const phase_graph_iface *source = nullptr;
    Layer background, cache;
    Random random;

    void create() override
    {
        Display::create();
        source = gui->plugin->get_phase_graph_iface();
        setInterceptsMouseClicks(false, false);
    }

    Size request() override { return Size{ get_int("size", 40), get_int("size", 40) }; }
    void place(Rectangle<int> area) override { setBounds(square(area)); }
    void resized() override
    {
        Display::resized();
        // odd sizes have the middle in the middle of a pixel
        size_x += size_x % 2 - 1;
        size_y += size_y % 2 - 1;
        background.reset();
    }

    void on_idle() override
    {
        if (get_int("refresh", 0))
            set();
    }

    void set() override
    {
        if (!source || !ready())
            return;
        render();
        repaint();
    }

    void create_layers()
    {
        const float ox = pad_x, oy = pad_y, sx = size_x, sy = size_y;
        background.create(getWidth(), getHeight(), screen_scale());
        cache.create(getWidth(), getHeight(), screen_scale());
        LayerGraphics on_background(background);
        Graphics &g = on_background.g;
        display_background(g, *style, size_x, size_y, pad_x, pad_y, BackgroundLook(*style, "CalfPhaseGraph"));
        g.setColour(rgba(0.35f, 0.4f, 0.2f));
        if (size_x > 128 && size_y > 128)
        {
            const Font font = sans_font(9.f);
            const float cx = pad_x + size_x / 2, cy = pad_y + size_y / 2;
            draw_text(g, font, "M", cx + 5, oy + 12);
            draw_text(g, font, "S", ox + 5, cy - 5);
            draw_text(g, font, "L", ox + 18, oy + 12);
            draw_text(g, font, "R", ox + sx - 22, oy + 12);
        }
        g.drawLine(ox, oy + sy / 2, ox + sx, oy + sy / 2, 1.f);
        g.drawLine(ox + sx / 2, oy, ox + sx / 2, oy + sy, 1.f);
        g.setColour(rgba(0, 0, 0, 0.2f));
        g.drawLine(ox, oy, ox + sx, oy + sy, 1.f);
        g.drawLine(ox, oy + sy, ox + sx, oy, 1.f);

        LayerGraphics on_cache(cache);
        Graphics &c = on_cache.g;
        background.draw(c);
    }

    void render()
    {
        if (!background.valid())
            create_layers();
        float *buffer = nullptr, fade = 0.05f;
        int length = 0, mode = 2, accuracy = 1;
        bool use_fade = true, display = true;
        source->get_phase_graph(param_no, &buffer, &length, &mode, &use_fade, &fade, &accuracy, &display);

        LayerGraphics on_cache(cache);
        Graphics &g = on_cache.g;
        g.reduceClipRegion(pad_x, pad_y, size_x, size_y);
        // random changes prevent the traces from staying forever because of rounding
        background.draw(g, 0, 0, use_fade && fade < 1.f ? jmin(1.f, fade * 0.35f + 0.05f + random.nextFloat() / 100.f) : 1.f);
        if (!display || !buffer)
            return;

        const int step = jmax(2, 12 - 2 * accuracy), rad = size_x / 2;
        const float cx = pad_x + size_x / 2, cy = pad_y + size_y / 2;
        // sizes of dots
        const float size = mode == 0 ? 1.f : mode == 1 ? 1.5f : 2.f, shift = mode == 0 ? 0.f : mode == 1 ? 0.25f : 0.5f;
        Path path;
        RectangleList<float> dots;
        for (int i = 0; i + 1 < length; i += step)
        {
            const float l = buffer[i], r = buffer[i + 1];
            if ((l == 0.f && r == 0.f) || !std::isfinite(l) || !std::isfinite(r))
                continue;
            // rotate by 45 degrees, so that mono signals are vertical
            const float x = cx + (l - r) * std::sqrt(0.5f) * rad, y = cy - (l + r) * std::sqrt(0.5f) * rad;
            if (mode < 3)
                dots.addWithoutMerging(Rectangle<float>(x - shift, y - shift, size, size));
            else if (path.isEmpty())
                path.startNewSubPath(x, y);
            else
                path.lineTo(x, y);
        }
        g.setColour(rgba(0.35f, 0.4f, 0.2f));
        if (mode < 3)
            g.fillRectList(dots);
        else if (mode == 3)
            g.fillPath(path);
        else
            g.strokePath(path, PathStrokeType(0.5f));
    }

    void paint(Graphics &g) override
    {
        if (cache.valid())
            cache.draw(g);
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct Tuner: public Display
{
    int note = 0, param_cents = -1;
    float cents = 0.f;
    Layer background;

    void create() override
    {
        Display::create();
        // the frame size isn't taken from the theme here
        pad_x = pad_y = 5;
        if (has("param_cents"))
            param_cents = gui->param_by_name(get("param_cents"));
        setInterceptsMouseClicks(false, false);
    }

    Size request() override { return Size{ get_int("width", 40), get_int("height", 40) }; }
    void resized() override
    {
        Display::resized();
        background.reset();
    }

    void on_idle() override
    {
        if (get_int("refresh", 0))
            set();
    }

    void set() override
    {
        const int new_note = param_no >= 0 ? (int)param_value(param_no) : 0;
        const float new_cents = param_cents >= 0 ? param_value(param_cents) : 0.f;
        if (new_note == note && new_cents == cents)
            return;
        note = new_note;
        cents = new_cents;
        repaint();
    }

    int dots() const { return jmax(1, (int)(size_x * 0.5f / 3)); }

    /// One line of the scale. Lines are placed on a circle with its centre below the display.
    void draw_line(Graphics &g, int dot, float width) const
    {
        const float rad = std::sqrt(2.f) / 2.f * size_x, angle = dot * pi / (dots() * 8) * 2;
        const float cx = pad_x + size_x / 2, cy = (int)(pad_x + size_y / 2 - size_y / 3 + rad);
        g.drawLine(cx + rad * std::sin(angle), cy - rad * std::cos(angle), cx, cy, width);
    }

    void paint(Graphics &g) override
    {
        if (!background.valid())
        {
            background.create(getWidth(), getHeight(), g.getInternalContext().getPhysicalPixelScaleFactor());
            LayerGraphics on_background(background);
            Graphics &bg = on_background.g;
            display_background(bg, *style, size_x, size_y, pad_x, pad_y, BackgroundLook());
            bg.reduceClipRegion(pad_x * 2, pad_y * 2, size_x - 2 * pad_x, size_y - 2 * pad_y);
            bg.setColour(rgba(0.35f, 0.4f, 0.2f, 0.3f));
            for (int i = 2; i < dots() + 2; i++)
            {
                draw_line(bg, i, 2);
                draw_line(bg, -i, 2);
            }
            draw_line(bg, 0, 6);
        }
        background.draw(g);
        g.reduceClipRegion(pad_x * 2, pad_y * 2, size_x - 2 * pad_x, size_y - 2 * pad_y);

        g.setColour(rgba(0.35f, 0.4f, 0.2f, 0.9f));
        const int dot = cents / 100 * 2.f * dots();
        draw_line(g, dot + (dot > 0) - (dot < 0), dot ? 2 : 6);
        if (!note)
            return;

        static const char *names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const float size = 9 * size_y / 25, margin = 10;
        const Font big = sans_font(size, true), medium = sans_font(size / 2, true), small = sans_font(size / 4);
        const String name = names[((note % 12) + 12) % 12];
        const Rectangle<float> ink = text_ink(big, name);
        const float x = pad_x + margin - ink.getX(), y = pad_y + margin - ink.getY();
        draw_text(g, big, name, x, y);
        draw_text(g, medium, String(note / 12 - 2), x + text_width(big, name), y);

        const char *titles[] = { "MIDI Note: ", "Cents: " };
        const String values[] = { String(note), String(cents, 4) };
        const Rectangle<float> number = text_ink(small, "-9.9999");
        const float title_width = jmax(text_ink(small, titles[0]).getWidth(), text_ink(small, titles[1]).getWidth());
        const float right = pad_x + size_x - number.getWidth() - margin;
        for (int i = 0; i < 2; i++)
        {
            const float line = pad_y + margin - number.getY() + i * (number.getHeight() + 5);
            draw_text(g, small, titles[i], right - title_width - margin, line);
            draw_text(g, small, values[i], right - number.getX(), line);
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

std::unique_ptr<Widget> create_graph(const String &element)
{
    if (element == "line-graph")
        return std::make_unique<LineGraph>();
    if (element == "phase-graph")
        return std::make_unique<PhaseGraph>();
    if (element == "tuner")
        return std::make_unique<Tuner>();
    return nullptr;
}

};
