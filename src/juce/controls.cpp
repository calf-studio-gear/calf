/* Calf DSP Library
 * JUCE user interface - knobs, meters and other controls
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
#include <calf/utils.h>
#include <algorithm>
#include <cmath>

using namespace juce;
using namespace calf_plugins;

namespace calf_juce {

static const float pi = MathConstants<float>::pi;

static String utf8(const std::string &s) { return String::fromUTF8(s.c_str()); }

////////////////////////////////////////////////////////////////////////////////////////////////////

struct TextWidget: public Widget
{
    Font font{ FontOptions{} };
    Colour colour;
    String text;
    int width_chars = 0;

    void create() override
    {
        const Style &style = gui->theme().style("calf-label");
        font = style.font();
        colour = style.colour("fg");
        // text may be wider than what width_chars reserves for it
        setPaintingIsUnclipped(true);
    }

    void set_text(const String &new_text)
    {
        if (text == new_text)
            return;
        text = new_text;
        repaint_text();
    }

    void repaint_text()
    {
        const int extra = jmax(0, text_width(font, text) - getWidth()) + 2;
        if (getParentComponent())
            getParentComponent()->repaint(getBounds().expanded(extra, 0));
    }

    Size request() override
    {
        return Size{ width_chars ? width_chars * text_width(font, "0") : text_width(font, text), text_height(font) };
    }

    void paint(Graphics &g) override
    {
        const int w = text_width(font, text);
        const float x = jmax(0.f, std::floor(get_float("align-x", 0.5f) * (getWidth() - w)));
        const float y = std::floor(jmax(0.f, get_float("align-y", 0.5f) * (getHeight() - text_height(font))));
        g.setColour(colour);
        draw_text_top(g, font, text, x, y);
    }
};

struct Label: public TextWidget
{
    void create() override
    {
        TextWidget::create();
        text = utf8(param_no != -1 && !has("text") ? std::string(props().name) : get("text"));
    }
};

struct Value: public TextWidget
{
    void create() override
    {
        TextWidget::create();
        width_chars = get_int("width", 0);
        if (!width_chars && param_no != -1)
            width_chars = props().get_char_count();
    }
    void set() override
    {
        if (param_no != -1)
            set_text(utf8(props().to_string(param_value(param_no))));
    }
    void send_status(const char *key, const char *value) override
    {
        if (param_no == -1 && get("key") == key)
            set_text(String::fromUTF8(value));
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct VUMeter: public Widget
{
    enum Mode { STANDARD, MONOCHROME, MONOCHROME_REVERSE, STANDARD_CENTER, MONOCHROME_CENTER };
    enum { led = 2, led_step = 3 };

    const Style *style = nullptr;
    Font font{ FontOptions{} };
    int mode = 0, position = 0;
    float hold = 0.f, falloff = 0.f;

    float value = 0.f, disp_value = 0.f, last_value = 0.f, last_falloff = 0.f;
    int64 last_hold = 0, last_falltime = 0;
    bool holding = false, falling = false;

    /// All LEDs lit, and all LEDs dimmed
    Layer lit, dimmed;
    Rectangle<int> leds;
    Rectangle<float> text_area;

    void create() override
    {
        style = &gui->theme().style("calf-vumeter");
        font = sans_font(8.f);
        mode = get_int("mode", 0);
        hold = get_float("hold", 0.f);
        falloff = get_float("falloff", 0.f);
        position = get_int("position", 0);
        setOpaque(false);
    }

    Size request() override { return Size{ get_int("width", 80), get_int("height", 18) }; }

    void set() override
    {
        if (param_no < 0)
            return;
        const float v = param_value(param_no);
        if (v != value || holding || falling)
        {
            value = v;
            repaint();
        }
    }

    void resized() override { lit.reset(); }

    static Colour led_colour(int mode, float ts)
    {
        switch (mode)
        {
            case STANDARD_CENTER:
                if (ts < 0.25f)
                    return rgba(1, ts / 0.25f, 0);
                if (ts > 0.75f)
                    return rgba(1, 1 - (ts - 0.75f) / 0.25f, 0);
                if (ts > 0.5f)
                    return rgba((ts - 0.5f) / 0.25f, 0.5f + (ts - 0.5f) * 2.f, 1 - (ts - 0.5f) / 0.25f);
                return rgba(1 - (ts - 0.25f) / 0.25f, 1.f - (ts * 2.f - 0.5f), (ts - 0.25f) / 0.25f);
            case MONOCHROME: case MONOCHROME_REVERSE: case MONOCHROME_CENTER:
                return rgba(0, 170.f / 255.f, 1);
            default:
                if (ts < 0.75f)
                    return rgba(ts / 0.75f, 0.5f + ts * 0.66f, 1 - ts / 0.75f);
                return rgba(1, 1 - (ts - 0.75f) / 0.25f, 0);
        }
    }

    void prepare(float scale)
    {
        const int w = getWidth(), h = getHeight(), bx = style->xthickness, by = style->ythickness;
        int x = bx, y = by, lw = w - 2 * bx + 1, lh = h - 2 * by;
        if (position)
        {
            const Rectangle<float> ink = text_ink(font, "-88.88");
            const int tw = roundToInt(ink.getWidth()), th = roundToInt(ink.getHeight());
            float tx = w / 2 - tw / 2, ty = 0;
            switch (position)
            {
                case 1: ty = by + y; y += th + y; lh -= th + y; break;
                case 2: tx = w - bx - x - tw; ty = h / 2 - th / 2; lw -= x + tw; break;
                case 3: ty = h - by - y - th; lh -= y + th; break;
                case 4: tx = bx + x; ty = h / 2 - th / 2; x += x + tw; lw -= x + tw; break;
            }
            text_area = Rectangle<float>(tx, ty, tw, th).translated(0, -ink.getY());
        }
        // a whole number of LEDs, without the space after the last one
        lw -= lw % led_step + 1;
        const Rectangle<int> frame(x, y, jmax(0, lw), jmax(0, lh));
        leds = frame.reduced(1);

        const float glass = style->prop("CalfVUMeter::glass", 1.f);
        lit.create(w, h, scale);
        {
            LayerGraphics on_lit(lit);
            Graphics &g = on_lit.g;
            fill_bevel(g, getLocalBounds().toFloat(), style->prop("CalfVUMeter::border-radius", 4.f), style->colour("bg"), style->prop("CalfVUMeter::bevel", 0.2f));
            g.setColour(Colours::black);
            g.fillRect(frame);
            for (int i = leds.getX(); i + led <= leds.getRight(); i += led_step)
            {
                const Colour c = led_colour(mode, (i - leds.getX()) / (float)leds.getWidth());
                g.setColour(c);
                g.fillRect(i, leds.getY(), 1, leds.getHeight());
                g.setColour(rgba(c.getFloatRed() * 0.7f, c.getFloatGreen() * 0.7f, c.getFloatBlue() * 0.7f));
                g.fillRect(i + 1, leds.getY(), 1, leds.getHeight());
            }
            if (glass > 0.f)
                fill_vertical(g, leds.toFloat(), { { 0.0, rgba(1, 1, 1, 0.25f * glass) }, { 0.5, rgba(0.5f, 0.5f, 0.5f, 0) }, { 1.0, rgba(0, 0, 0, 0.25f * glass) } });
        }
        dimmed.create(w, h, scale);
        LayerGraphics on_dimmed(dimmed);
        Graphics &g = on_dimmed.g;
        lit.draw(g);
        const float top = 0.05f + 0.15f * glass, dark = 0.05f;
        fill_vertical(g, leds.toFloat(), { { 0.0, rgba(top, top, top, 0.7f) }, { 0.4, rgba(dark, dark, dark, 0.7f) },
            { 0.401, rgba(dark, dark, dark, 0.7f + 0.2f * glass) }, { 1.0, rgba(dark, dark, dark, 0.7f + 0.05f * glass) } });
    }

    void paint(Graphics &g) override
    {
        if (!lit.valid())
            prepare(g.getInternalContext().getPhysicalPixelScaleFactor());
        lit.draw(g);

        const int64 time = Time::getHighResolutionTicks() * 1000000 / Time::getHighResolutionTicksPerSecond();
        const float value_orig = jlimit(0.f, 1.f, value);
        float v = value_orig;
        if (falloff > 0.f && mode != MONOCHROME_REVERSE)
        {
            const float seconds = (time - last_falltime) / 1000000.f;
            last_falloff = jmax(0.f, last_falloff - last_falloff * seconds * falloff, value_orig);
            v = last_falloff;
            last_falltime = time;
            falling = last_falloff > 0.00000001f;
        }
        else
            falling = false;

        const int w = leds.getWidth(), full = w + 1;
        // areas with LEDs off
        RectangleList<int> off;
        auto dim = [&](int x, int width) {
            const Rectangle<int> r = Rectangle<int>(leds.getX() + x, leds.getY(), jmax(0, width), leds.getHeight()).getIntersection(leds);
            if (!r.isEmpty())
                off.add(r);
        };
        const float draw = std::log10(1 + v * 9);
        if (hold > 0.f)
        {
            if (time - (int64)(hold * 1000000) > last_hold)
            {
                // time's up, reset
                last_value = v;
                last_hold = time;
                holding = false;
                disp_value = value_orig;
            }
            if (mode == MONOCHROME_REVERSE ? v < last_value : v > last_value)
            {
                last_value = v;
                last_hold = time;
                holding = true;
            }
        }
        if (mode == STANDARD_CENTER)
        {
            const int side = roundToInt((1 - draw) / 2.f * full);
            dim(0, side);
            dim(w - side, side);
        }
        else if (hold > 0.f)
        {
            const float draw_last = std::log10(1 + last_value * 9);
            if (mode == MONOCHROME_REVERSE)
            {
                int hold_x = roundToInt(draw_last * full);
                hold_x = jmax(0, hold_x - (hold_x % led_step + 1));
                int val_x = roundToInt((1 - draw) * full);
                val_x -= val_x % led_step;
                dim(0, hold_x);
                dim(hold_x + led_step, w - val_x - hold_x - led_step);
            }
            else
            {
                int hold_x = roundToInt((1 - draw_last) * full);
                hold_x -= hold_x % led_step;
                int val_x = roundToInt(draw * full);
                val_x -= val_x % led_step;
                dim(val_x, w - hold_x - led_step - val_x);
                dim(w - hold_x, hold_x);
            }
        }
        else if (mode == MONOCHROME_REVERSE)
            dim(0, roundToInt(draw * w));
        else
            dim(roundToInt(draw * w), w);

        if (!off.isEmpty())
        {
            Graphics::ScopedSaveState save(g);
            if (g.reduceClipRegion(off))
                dimmed.draw(g);
        }

        if (position)
        {
            const bool reverse = mode == MONOCHROME_REVERSE;
            if (reverse ? value < disp_value : value > disp_value)
                disp_value = value;
            const String text = disp_value < 1.0 / 32768.0 ? String("-inf") : String(dsp::amp2dB(disp_value), 2);
            g.setColour(style->colour("fg", disp_value > 1.f && !reverse ? ACTIVE : NORMAL));
            draw_text(g, font, text, text_area.getX() + (text_area.getWidth() - text_ink(font, text).getWidth()) / 2.f, text_area.getY());
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct Led: public Widget
{
    const Style *style = nullptr;
    float value = 0.f;

    void create() override { style = &gui->theme().style("calf-led"); }
    Size request() override { return get_int("size", 1) ? Size{ 24, 18 } : Size{ 19, 14 }; }

    void set() override
    {
        if (param_no < 0 || param_value(param_no) == value)
            return;
        value = param_value(param_no);
        repaint();
    }

    void paint(Graphics &g) override
    {
        const int ox = style->xthickness, oy = style->ythickness;
        const Rectangle<int> inner = getLocalBounds().reduced(ox, oy), lamp = inner.reduced(1);
        fill_bevel(g, getLocalBounds().toFloat(), style->prop("CalfLed::border-radius", 4.f), style->colour("bg"), style->prop("CalfLed::bevel", 0.2f));
        g.setColour(Colours::black);
        g.fillRect(inner);
        if (lamp.isEmpty())
            return;

        // even modes are blue, odd ones are red; 0 and 1 are on/off, 6 and 7 combine both colours
        const int mode = get_int("mode", 0);
        bool red = mode == 1 || mode == 3 || mode == 5;
        float v = value;
        if (mode == 4 || mode == 5)
            v = jmin(v, 1.f);
        else if (mode == 6)
            red = v >= 1.f;
        else if (mode == 7)
        {
            red = v >= 1.f || v < 0.f;
            v = v > 0.f ? 1.f : 0.f;
        }
        else if (mode < 2 || mode > 7)
            v = v > 0.f ? 1.f : 0.f;
        if (mode >= 6 && red)
            v = 1.f;
        v = jmax(0.f, v);

        ColourGradient grad;
        grad.isRadial = true;
        grad.point1 = Point<float>(getWidth() / 2, getHeight() / 2);
        grad.point2 = grad.point1.translated(jmax(inner.getWidth(), inner.getHeight()) / 2, 0.f);
        auto add = [&](double pos, float r0, float r1, float g0, float g1, float b0, float b1) {
            grad.addColour(pos, rgba(jmin(1.f, r0 + (r1 - r0) * v), jmin(1.f, g0 + (g1 - g0) * v), jmin(1.f, b0 + (b1 - b0) * v)));
        };
        if (red)
        {
            add(0.0, 0.35f, 1.0f, 0, 0.5f, 0, 0.2f);
            add(0.5, 0.2f, 0.8f, 0, 0.2f, 0, 0.1f);
            add(1.0, 0.1f, 0.66f, 0, 0.1f, 0, 0);
        }
        else
        {
            add(0.0, 0, 0.2f, 0.25f, 1.0f, 0.35f, 1.0f);
            add(0.5, 0, 0.1f, 0.15f, 0.6f, 0.2f, 0.75f);
            add(1.0, 0, 0, 0.1f, 0.3f, 0.1f, 0.5f);
        }
        g.setGradientFill(grad);
        g.fillRect(lamp);

        const float glass = style->prop("CalfLed::glass", 1.f);
        if (glass > 0.f)
        {
            ColourGradient shine = ColourGradient::vertical(rgba(1, 1, 1, 0.4f * glass), inner.getY(), rgba(0, 0, 0, 0.2f * glass), inner.getBottom());
            shine.addColour(0.4, rgba(1, 1, 1, 0.1f * glass));
            shine.addColour(0.401, rgba(0, 0, 0, 0));
            g.setGradientFill(shine);
            g.fillRect(lamp);
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct MeterScale: public Widget
{
    const Style *style = nullptr;
    std::vector<double> marker;

    void create() override
    {
        style = &gui->theme().style("calf-meterscale");
        marker = get_vector("marker", "0 0.5 1");
        setInterceptsMouseClicks(false, false);
    }

    Size request() override { return Size{ 40, style->ythickness * 2 + 8 + 4 * (get_int("dots", 0) == 3 ? 2 : 1) }; }

    void paint(Graphics &g) override
    {
        const Font font = sans_font(8.f);
        const float w = getWidth(), h = getHeight(), text_margin = 3, dot = 2, dot_margin = 2;
        const int position = get_int("position", 0), dots = get_int("dots", 0);
        const Rectangle<float> ink = text_ink(font, "-88.88");
        const float reserved = position == 2 || position == 4 ? ink.getWidth() + 2 * text_margin : 0;
        const float bar_x = style->xthickness + (position == 4 ? reserved : 0), bar_w = w - reserved - 2 * style->xthickness;

        float text_y = h / 2, dot_y = h - dot / 2;
        if (dots == 1)
        {
            text_y = dot + dot_margin + ink.getHeight();
            dot_y = dot / 2;
        }
        else if (dots == 2)
            text_y = h - dot - dot_margin - ink.getHeight() + ink.getY();
        else if (dots == 3)
            text_y = h / 2 - ink.getY() / 2;

        g.setColour(style->colour("fg"));
        for (double m : marker)
        {
            const float pos = std::log10(1 + m * 9), x = bar_x + bar_w * pos;
            if (dots)
                g.fillEllipse(x - dot / 2, dot_y - dot / 2, dot, dot);
            if (dots == 3)
                g.fillEllipse(x - dot / 2, 0, dot, dot);
            const String text = pos < 1.0 / 32768.0 ? String("-inf") : String(roundToInt(dsp::amp2dB(m)));
            draw_text(g, font, text, jlimit(0.f, w, x - text_ink(font, text).getWidth() / 2), text_y);
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Base for controls that move a parameter in its whole range. The value is mapped to 0..1.
struct RangeControl: public Widget
{
    double value = 0.;
    /// Position from which the dragging was started
    double start_value = 0.;
    Point<float> start_pos;
    bool fine = false;

    void set() override
    {
        if (param_no < 0)
            return;
        const double v = jlimit(0., 1., (double)props().to_01(param_value(param_no)));
        if (v == value)
            return;
        value = v;
        repaint();
    }

    void change(double v)
    {
        if (param_no < 0)
            return;
        gui->set_param_value(param_no, props().from_01(jlimit(0., 1., v)));
    }

    /// Move by a number of steps, counted from the beginning of the range to avoid accumulation of errors
    void step(int count, bool wrap = false)
    {
        if (param_no < 0)
            return;
        const double increment = props().get_increment();
        const int nsteps = increment > 0. ? jmax(1, roundToInt(1. / increment)) : 100;
        int pos = roundToInt(value * nsteps) + count;
        if (wrap)
            pos = ((pos % nsteps) + nsteps) % nsteps;
        change(pos / (double)nsteps);
    }

    void mouseDoubleClick(const MouseEvent &e) override
    {
        if (param_no >= 0 && e.mods.isLeftButtonDown())
            gui->set_param_value(param_no, props().def_value);
    }

    void start_drag(const MouseEvent &e)
    {
        start_value = value;
        start_pos = e.position;
        fine = e.mods.isShiftDown();
    }

    bool keyPressed(const KeyPress &key) override
    {
        if (key == KeyPress::homeKey)
            change(0.);
        else if (key == KeyPress::endKey)
            change(1.);
        else if (key == KeyPress::upKey)
            step(1);
        else if (key == KeyPress::downKey)
            step(-1);
        else
            return false;
        return true;
    }

    /// @return +1 or -1 for wheel movements, 0 if there's nothing to do
    static int wheel_direction(const MouseWheelDetails &wheel)
    {
        if (wheel.deltaY == 0.f || wheel.isInertial)
            return 0;
        return (wheel.deltaY > 0.f) != wheel.isReversed ? 1 : -1;
    }
};

struct Knob: public RangeControl
{
    enum Type { NORMAL_KNOB, CENTRED, REVERSED, ENDLESS };

    const Style *style = nullptr;
    Image image;
    int type = 0;
    std::vector<double> ticks;

    void create() override
    {
        const int size = get_int("size", 2);
        type = get_int("type", 0);
        style = &gui->theme().style("calf-knob" + std::to_string(size));
        image = gui->theme().image("knob_" + String(size));
        setWantsKeyboardFocus(true);
        if (param_no < 0)
            return;

        const parameter_properties &p = props();
        if (has("ticks"))
            ticks = get_vector("ticks", "");
        else if (type == CENTRED)
            ticks = { p.min, p.from_01(0.5), p.max };
        else if (type == ENDLESS)
            ticks = { p.min, p.from_01(0.25), p.from_01(0.5), p.from_01(0.75), p.max };
        else
            ticks = { p.min, p.max };
        std::sort(ticks.begin(), ticks.end());
        for (double &t : ticks)
            t = jlimit(0., 1., (double)p.to_01(t));
    }

    Size request() override { return Size{ image.getWidth(), image.getHeight() }; }

    bool is_lit(double deg, double phase, double start, double last, double tick_width) const
    {
        switch (type)
        {
            case CENTRED:
                return (deg > 270 && deg <= phase && phase > 270) || (deg <= 270 && deg > phase && phase < 270)
                    || (deg == start && phase == start) || (deg == 270 && phase > 270);
            case REVERSED:
                return deg > phase || phase == start;
            case ENDLESS:
                for (double t : ticks)
                {
                    const double distance = std::fmod(start + t * 360. - phase + 360., 360.);
                    if (distance > 360. - tick_width || distance < tick_width)
                        return true;
                }
                return deg > phase && deg > last + tick_width && last < phase;
            default:
                return !(deg > phase || phase == start);
        }
    }

    void paint(Graphics &g) override
    {
        if (image.isNull())
            return;
        const int x = (getWidth() - image.getWidth()) / 2, y = (getHeight() - image.getHeight()) / 2;
        g.setOpacity(1.f);
        g.drawImageAt(image, x, y);

        const float rad = image.getWidth() / 2.f, xc = x + rad, yc = y + rad;
        const float ring_margin = style->prop("CalfKnob::ring-margin", 4.f), ring_width = style->prop("CalfKnob::ring-width", 3.8f);
        const float tick_margin = style->prop("CalfKnob::tick-margin", 9.f), tick_width = style->prop("CalfKnob::tick-width", 1.f);
        const float tick_length = style->prop("CalfKnob::tick-length", 5.f);

        const double start = type == ENDLESS ? -90. : 135., range = type == ENDLESS ? 360. : 270., end = start + range;
        const double phase = value * range + start;

        // pin
        const float angle = degreesToRadians((float)phase), c = std::cos(angle), s = std::sin(angle);
        g.setColour(style->colour("fg", ACTIVE));
        g.drawLine(xc + (rad - tick_margin) * c, yc + (rad - tick_margin) * s,
            xc + (rad - tick_margin - tick_length) * c, yc + (rad - tick_margin - tick_length) * s, tick_width);

        // ring, interrupted by ticks
        const double tick = 2. / ((rad - ring_margin) * 2 * pi) * 360., half = tick / 2., gap = tick + half;
        auto arc = [&](double from, double to, bool lit) {
            if (to <= from)
                return;
            Path path;
            add_arc(path, xc, yc, rad - ring_margin, degreesToRadians((float)from), degreesToRadians((float)to));
            g.setColour(style->colour("fg", lit ? PRELIGHT : NORMAL).withAlpha(lit
                ? style->prop("CalfKnob::alpha-prelight", 1.f) : style->prop("CalfKnob::alpha-normal", 0.2f)));
            g.strokePath(path, PathStrokeType(ring_width));
        };

        std::vector<double> events = { start, end };
        if (type != ENDLESS)
            events.push_back(phase);
        std::sort(events.begin(), events.end());

        size_t next_tick = 0;
        double deg = start, last = start, next_end = 0.;
        while (deg <= end)
        {
            if (next_tick < ticks.size() && deg == start + ticks[next_tick] * range)
            {
                // fill the space before the tick, then draw the tick itself
                const double before = deg - gap;
                if (last < before)
                    arc(last, jmax(last, jmin(next_end, before)), is_lit(before, phase, start, last, gap));
                arc(deg - half, deg + half, is_lit(deg, phase, start, end, gap));
                last = deg + gap;
                next_tick++;
                next_end = next_tick < ticks.size() ? ticks[next_tick] * range + start - gap : end;
            }
            else
            {
                // position of the knob
                if (last < deg)
                    arc(last, jmin(next_end, deg), is_lit(deg, phase, start, last, gap));
                last = deg;
            }
            if (deg >= end)
                break;
            for (double e : events)
            {
                if (e > deg)
                {
                    deg = e;
                    break;
                }
            }
            if (next_tick < ticks.size())
                deg = jmin(deg, start + ticks[next_tick] * range);
        }
    }

    void mouseDown(const MouseEvent &e) override
    {
        Widget::mouseDown(e);
        start_drag(e);
    }

    void mouseDrag(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        if (e.mods.isShiftDown() != fine)
            start_drag(e);
        const double move = (start_pos.y - e.position.y) / (fine ? 2500. : 250.);
        double v = start_value + move;
        if (type == ENDLESS)
            v -= std::floor(v);
        else if (type == CENTRED)
        {
            // the knob stops for a while in the central position
            v = start_value + (start_value > 0.5 ? 0.1 : start_value < 0.5 ? -0.1 : 0.) + move;
            v = v > 0.6 ? v - 0.1 : v < 0.4 ? v + 0.1 : 0.5;
        }
        change(v);
    }

    void mouseWheelMove(const MouseEvent &, const MouseWheelDetails &wheel) override
    {
        if (const int dir = wheel_direction(wheel))
            step(dir, type == ENDLESS);
    }
};

struct Fader: public RangeControl
{
    const bool horizontal;
    const Style *style = nullptr;
    Image image;
    Font font{ FontOptions{} };
    int slider_length = 38, slider_width = 25;
    bool inverted = false, hover = false, dragging = false, at_bottom = false;

    Fader(bool _horizontal) : horizontal(_horizontal) {}

    void create() override
    {
        const int size = get_int("size", 2);
        style = &gui->theme().style(size == 1 ? "calf-scale-small" : "calf-scale-big");
        slider_length = (int)style->prop("GtkScale::slider-length", 31.f);
        slider_width = (int)style->prop("GtkScale::slider-width", 14.f);
        image = gui->theme().image("slider_" + String(size) + (horizontal ? "_horiz" : "_vert"));
        font = style->font();
        inverted = get_int("inverted", 0) > 0;
        at_bottom = get("position") == "bottom";
        setWantsKeyboardFocus(true);
    }

    int text_space() const { return horizontal ? text_height(font) + 2 : 0; }

    Size request() override
    {
        const int size = get_int("size", 2) * 100;
        if (horizontal)
            return Size{ has("width") ? get_int("width", 200) : size, slider_width + 2 + text_space() };
        return Size{ slider_width + 2, has("height") ? get_int("height", 200) : size };
    }

    /// Area of the fader without the value
    Rectangle<int> trough() const
    {
        const int thickness = slider_width + 2;
        if (!horizontal)
            return Rectangle<int>((getWidth() - thickness) / 2, 0, thickness, getHeight());
        const int y = (getHeight() - thickness - text_space()) / 2 + (at_bottom ? 0 : text_space());
        return Rectangle<int>(0, y, getWidth(), thickness);
    }

    double travel() const { return jmax(1, (horizontal ? trough().getWidth() : trough().getHeight()) - slider_length); }

    Rectangle<int> slider() const
    {
        const Rectangle<int> t = trough();
        const int pos = (int)((inverted ? 1. - value : value) * travel());
        return horizontal ? t.withX(t.getX() + pos).withWidth(slider_length) : t.withY(t.getY() + pos).withHeight(slider_length);
    }

    /// Draw a part of the image, starting at a given distance along it
    void slice(Graphics &g, int src, int length, Point<int> dest) const
    {
        if (horizontal)
            g.drawImage(image, dest.x, dest.y, length, image.getHeight(), src, 0, length, image.getHeight());
        else
            g.drawImage(image, dest.x, dest.y, image.getWidth(), length, 0, src, image.getWidth(), length);
    }

    void paint(Graphics &g) override
    {
        if (image.isNull())
            return;
        // The image consists of the first end, a piece of the trough, the second end,
        // the highlighted slider and the normal slider
        const Rectangle<int> t = trough();
        const int full = horizontal ? image.getWidth() : image.getHeight(), len = slider_length;
        const int size = horizontal ? t.getWidth() : t.getHeight(), piece = full - 4 * len;
        auto at = [&](int pos) { return horizontal ? t.getPosition().translated(pos, 0) : t.getPosition().translated(0, pos); };
        g.setOpacity(1.f);
        slice(g, 0, len, at(0));
        slice(g, full - 3 * len, len, at(size - len));
        if (piece > 0)
            for (int pos = len; pos < size - len; pos += piece)
                slice(g, len, jmin(piece, size - len - pos), at(pos));
        slice(g, full - (hover || dragging ? 2 : 1) * len, len, slider().getPosition());

        if (horizontal && param_no >= 0)
        {
            const String text = utf8(props().to_string(props().from_01(value)));
            const int w = text_width(font, text);
            const Rectangle<int> s = slider();
            g.setColour(style->colour("fg"));
            draw_text_top(g, font, text, jlimit(0, jmax(0, getWidth() - w), s.getCentreX() - w / 2),
                at_bottom ? t.getBottom() + 2 : t.getY() - text_space());
        }
    }

    void set_hover(bool state)
    {
        if (hover == state)
            return;
        hover = state;
        repaint();
    }

    void mouseMove(const MouseEvent &e) override { set_hover(slider().contains(e.getPosition())); }
    void mouseExit(const MouseEvent &) override { set_hover(false); }

    void mouseDown(const MouseEvent &e) override
    {
        Widget::mouseDown(e);
        if (!e.mods.isLeftButtonDown() || !trough().contains(e.getPosition()))
            return;
        const Rectangle<int> s = slider();
        if (s.contains(e.getPosition()))
        {
            dragging = true;
            start_drag(e);
            repaint();
        }
        else
        {
            const bool forward = horizontal ? e.x > s.getX() : e.y > s.getY();
            step(forward != inverted ? 10 : -10);
        }
    }

    void mouseDrag(const MouseEvent &e) override
    {
        if (!dragging)
            return;
        if (e.mods.isShiftDown() != fine)
            start_drag(e);
        const double pixels = horizontal ? e.position.x - start_pos.x : e.position.y - start_pos.y;
        change(start_value + (inverted ? -1 : 1) * pixels / travel() / (fine ? 10. : 1.));
    }

    void mouseUp(const MouseEvent &) override
    {
        dragging = false;
        repaint();
    }

    void mouseWheelMove(const MouseEvent &, const MouseWheelDetails &wheel) override
    {
        // vertical faders follow the wheel visually, no matter which end is the minimum
        const int dir = wheel_direction(wheel);
        if (dir)
            step(horizontal || inverted ? dir : -dir);
    }
};

struct Toggle: public RangeControl
{
    Image image;
    Size size;

    void create() override
    {
        const int n = get_int("size", 2);
        const Style &style = gui->theme().style("calf-toggle" + std::to_string(n));
        size = Size{ style.xthickness, style.ythickness };
        const String name = "toggle_" + String(n);
        if (has("icon"))
            image = gui->theme().image(name + "_" + utf8(get("icon")));
        if (image.isNull())
            image = gui->theme().image(name);
        setWantsKeyboardFocus(true);
    }

    Size request() override { return size; }

    void paint(Graphics &g) override
    {
        // the upper half is for the "off" state
        const int w = image.getWidth(), h = image.getHeight() / 2;
        g.setOpacity(1.f);
        g.drawImage(image, getWidth() / 2 - w / 2, getHeight() / 2 - h / 2, w, h, 0, value >= 0.5 ? h : 0, w, h);
    }

    void toggle() { change(value > 0. ? 0. : 1.); }

    void mouseDown(const MouseEvent &e) override
    {
        Widget::mouseDown(e);
        if (e.mods.isLeftButtonDown())
            toggle();
    }
    void mouseDoubleClick(const MouseEvent &) override {}

    bool keyPressed(const KeyPress &key) override
    {
        if (key != KeyPress::returnKey && key != KeyPress::spaceKey)
            return false;
        toggle();
        return true;
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Sets the tempo by clicking
struct TapButton: public Widget
{
    /// not active, waiting for the next click, being pressed
    Image images[3];
    int state = 0;
    uint32 last_time = 0;
    float avg_value = 0.f;

    void create() override
    {
        images[0] = gui->theme().image("tap_inactive");
        images[1] = gui->theme().image("tap_prelight");
        images[2] = gui->theme().image("tap_active");
        // margins of the images are allowed to overlap other widgets
        setPaintingIsUnclipped(true);
    }
    Size request() override { return Size{ 70, 70 }; }
    int entry_param() const override { return -1; }

    void set_state(int new_state)
    {
        if (state == new_state)
            return;
        state = new_state;
        repaint();
    }

    void paint(Graphics &g) override
    {
        g.setOpacity(1.f);
        g.drawImageAt(images[state], getWidth() / 2 - images[state].getWidth() / 2, getHeight() / 2 - images[state].getHeight() / 2);
    }

    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        const uint32 time = jmax((uint32)1, Time::getMillisecondCounter());
        if (last_time)
        {
            const float period = time - last_time;
            avg_value = avg_value > 0.f ? (avg_value * 3 + period) / 4.f : period;
            const float bpm = 60000.f / avg_value;
            if (bpm > 30.f && bpm < 300.f && param_no >= 0)
                gui->set_param_value(param_no, bpm);
        }
        last_time = time;
        set_state(2);
    }
    void mouseUp(const MouseEvent &) override { set_state(last_time ? 1 : 0); }

    void on_idle() override
    {
        if (!last_time || Time::getMillisecondCounter() - last_time < 2000)
            return;
        last_time = 0;
        avg_value = 0.f;
        set_state(0);
    }
};

/// Sets the parameter to its maximum for as long as it is pressed
struct PushButton: public Widget
{
    const Style *style = nullptr;
    Font font{ FontOptions{} };
    String text;
    Rectangle<int> padding;
    bool pressed = false, hover = false;

    void create() override
    {
        style = &gui->theme().style("calf-button");
        font = style->font();
        if (param_no >= 0)
            text = utf8(props().name);
    }

    Size request() override
    {
        // 10 and 6 pixels are the inner border, and one more is what GtkButton always adds
        return Size{ text_width(font, text) + 2 * (style->xthickness + 1 + 10), text_height(font) + 2 * (style->ythickness + 1 + 6) };
    }
    int entry_param() const override { return -1; }

    void paint(Graphics &g) override
    {
        const Rectangle<float> all = getLocalBounds().toFloat(), hole = all.reduced(style->xthickness, style->ythickness);
        const float radius = style->prop("CalfButton::border-radius", 4.f), ox = style->xthickness;
        const State state = pressed ? ACTIVE : hover ? PRELIGHT : NORMAL;
        draw_bevel(g, all, radius, -style->prop("CalfButton::inset", 0.2f));
        g.setColour(rgba(0, 0, 0, 0.6f));
        g.fillRoundedRectangle(hole, jmax(0.f, radius - ox));
        fill_bevel(g, hole.reduced(1), jmax(0.f, radius - ox - 1), style->colour("bg", state), style->prop("CalfButton::bevel", 0.2f));
        g.setColour(style->colour("fg", state));
        draw_text_top(g, font, text, (getWidth() - text_width(font, text)) / 2, (getHeight() - text_height(font)) / 2);
    }

    void press(bool state)
    {
        if (pressed == state)
            return;
        pressed = state;
        if (param_no >= 0)
            gui->set_param_value(param_no, pressed ? props().max : props().min);
        repaint();
    }

    void mouseEnter(const MouseEvent &) override { hover = true; repaint(); }
    void mouseExit(const MouseEvent &) override { hover = false; repaint(); }
    void mouseDown(const MouseEvent &e) override { if (e.mods.isLeftButtonDown()) press(true); }
    void mouseUp(const MouseEvent &) override { press(false); }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Selects a value of a parameter, or one of the items from a list provided by the plugin
struct Combo: public Widget
{
    struct Item { std::string key; String label; };

    const Style *style = nullptr;
    Font font{ FontOptions{} };
    Image arrow;
    std::vector<Item> items;
    int current = -1;
    bool hover = false;
    std::string last_list, last_key;

    void create() override
    {
        style = &gui->theme().style("calf-combobox");
        font = style->font();
        arrow = gui->theme().image("combo_arrow");
        if (param_no >= 0 && props().choices)
            for (int j = (int)props().min; j <= (int)props().max; j++)
                items.push_back(Item{ std::to_string(j), String::fromUTF8(props().choices[j - (int)props().min]) });
    }

    Size request() override
    {
        int w = 0;
        for (auto &i : items)
            w = jmax(w, text_width(font, i.label));
        // GtkCellView and GtkButton add their own margins
        const int margin = 2 * get_int("border", 0);
        return Size{ w + 22 + 3 * style->xthickness + margin, text_height(font) + 6 + 2 * style->ythickness + margin };
    }
    int entry_param() const override { return -1; }

    void set_current(int index)
    {
        if (current == index)
            return;
        current = index;
        repaint();
    }

    void set() override
    {
        if (param_no >= 0)
            set_current((int)param_value(param_no) - (int)props().min);
    }

    void send_status(const char *key, const char *value) override
    {
        if (has("key") && get("key") == key && last_list != value)
        {
            last_list = value;
            items.clear();
            StringArray lines;
            lines.addLines(String::fromUTF8(value));
            for (auto &l : lines)
            {
                if (l.isEmpty())
                    continue;
                const String name = l.upToFirstOccurrenceOf("\t", false, false);
                items.push_back(Item{ name.toStdString(), l.containsChar('\t') ? l.fromFirstOccurrenceOf("\t", false, false) : name });
            }
            select_key();
            gui->queue_layout();
            repaint();
        }
        if (has("current-key") && get("current-key") == key)
        {
            last_key = value;
            select_key();
        }
    }

    void select_key()
    {
        int index = -1;
        for (int i = 0; i < (int)items.size(); i++)
            if (items[i].key == last_key)
                index = i;
        set_current(index);
    }

    /// Item chosen by the user
    void choose(int index)
    {
        if (index < 0 || index >= (int)items.size() || index == current)
            return;
        set_current(index);
        if (has("setter-key"))
            free(gui->plugin->configure(get("setter-key").c_str(), items[index].key.c_str()));
        else if (param_no >= 0)
            gui->set_param_value(param_no, index + props().min);
    }

    void paint(Graphics &g) override
    {
        const int px = style->xthickness, py = style->ythickness;
        const String text = isPositiveAndBelow(current, (int)items.size()) ? items[current].label : String();
        BackgroundLook look(*style, "CalfCombobox");
        look.brightness = text.isNotEmpty() && CharacterFunctions::isWhitespace(text[0]) ? 0.f : 1.f;
        look.lights = hover ? style->prop("CalfCombobox::lightshover", 0.5f) : style->prop("CalfCombobox::lights", 0.f);
        look.dull = hover ? style->prop("CalfCombobox::dullhover", 0.1f) : style->prop("CalfCombobox::dull", 0.25f);
        display_background(g, *style, getWidth() - 2 * px, getHeight() - 2 * py, px, py, look);

        g.setOpacity(1.f);
        g.drawImageAt(arrow, getWidth() - px - arrow.getWidth(), (getHeight() - arrow.getHeight()) / 2);
        g.reduceClipRegion(getLocalBounds().withTrimmedRight(px + arrow.getWidth()));
        g.setColour(style->colour("text", hover ? PRELIGHT : NORMAL));
        draw_text_top(g, font, text, px + 3, (getHeight() - text_height(font)) / 2);
    }

    void mouseEnter(const MouseEvent &) override { hover = true; repaint(); }
    void mouseExit(const MouseEvent &) override { hover = false; repaint(); }

    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown() || items.empty())
            return;
        PopupMenu menu;
        for (int i = 0; i < (int)items.size(); i++)
            menu.addItem(i + 1, items[i].label, true, i == current);
        menu.setLookAndFeel(&getLookAndFeel());
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(this).withMinimumWidth(getWidth()).withInitiallySelectedItem(current + 1),
            [self = SafePointer<Combo>(this)](int result) {
                if (self && result > 0)
                    self->choose(result - 1);
            });
    }

    void mouseWheelMove(const MouseEvent &, const MouseWheelDetails &wheel) override
    {
        if (const int dir = RangeControl::wheel_direction(wheel))
            choose(current - dir);
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// A picture of the keyboard, used as a scale for the curve
struct Keyboard: public Widget
{
    int nkeys = 0;
    void create() override
    {
        nkeys = get_int("octaves", 4) * 7 + 1;
        setInterceptsMouseClicks(false, false);
    }
    Size request() override { return Size{ 11 * nkeys + 1, 40 }; }
    void place(Rectangle<int> area) override
    {
        setBounds(area.withSizeKeepingCentre(req.w, area.getHeight()));
    }

    void paint(Graphics &g) override
    {
        const float h = getHeight() - 1;
        for (int i = 0; i < nkeys; i++)
        {
            const Rectangle<float> key(0.5f + 11 * i, 0.5f, 11, h);
            fill_vertical(g, key, { { 0.0, rgba(0.25f, 0.25f, 0.2f) }, { 0.1, rgba(0.957f, 0.914f, 0.925f) }, { 1.0, rgba(0.796f, 0.787f, 0.662f) } });
            g.setColour(rgba(0, 0, 0, 0.5f));
            g.drawRect(key.expanded(0.5f), 1.f);
        }
        for (int i = 0; i < nkeys - 1; i++)
        {
            if (!((1 << (i % 7)) & 59))
                continue;
            const Rectangle<float> key(8.5f + 11 * i, 0.5f, 6, h * 3 / 5);
            fill_vertical(g, key, { { 0.0, Colours::black }, { 0.1, rgba(0.27f, 0.27f, 0.27f) }, { 1.0, Colours::black } });
            fill_vertical(g, key.reduced(1, 0).withHeight(std::floor(key.getHeight() * 0.8f + 0.5f)), { { 0.0, Colours::black }, { 0.1, rgba(0.55f, 0.55f, 0.55f) },
                { 0.5, rgba(0.45f, 0.45f, 0.45f) }, { 0.5001, rgba(0.35f, 0.35f, 0.35f) }, { 1.0, rgba(0.25f, 0.25f, 0.25f) } });
        }
        fill_vertical(g, getLocalBounds().toFloat().withHeight(std::floor(getHeight() * 0.2f)), { { 0.0, rgba(0, 0, 0, 0.4f) }, { 1.0, rgba(0, 0, 0, 0) } });
    }
};

/// Editor of a curve made of line segments, stored in a configure variable
struct Curve: public Widget
{
    typedef std::vector<Point<float>> Points;
    Points points{ { 0.f, 1.f }, { 1.f, 1.f } };
    int current = -1;
    bool hide_current = false;
    size_t limit = 0;

    void create() override { limit = (size_t)jmax(2, get_int("maxpoints", 1000)); }
    Size request() override { return Size{ 64, 32 }; }
    int entry_param() const override { return -1; }

    // the value of 1 is at the top
    Point<float> to_screen(Point<float> p) const { return { p.x * (getWidth() - 2) + 1, (1 - p.y) * (getHeight() - 2) + 1 }; }
    Point<float> from_screen(Point<float> p) const { return { (p.x - 1) / jmax(1, getWidth() - 2), 1 - (p.y - 1) / jmax(1, getHeight() - 2) }; }

    void send_configure(const char *key, const char *value) override
    {
        if (get("key") != key || !*value)
            return;
        StringArray tokens;
        tokens.addTokens(String(value), " \n", "");
        tokens.removeEmptyStrings();
        Points pts;
        const int count = tokens[0].getIntValue();
        for (int i = 0; i < count && pts.size() < limit && 2 * i + 2 < tokens.size(); i++)
            pts.push_back({ tokens[2 * i + 1].getFloatValue(), tokens[2 * i + 2].getFloatValue() });
        if (pts.size() < 2)
            return;
        if (pts.size() != points.size())
            current = -1;
        points = pts;
        repaint();
    }

    void changed()
    {
        String text = String((int)points.size()) + "\n";
        for (auto &p : points)
            text << p.x << " " << p.y << "\n";
        free(gui->plugin->configure(get("key").c_str(), text.toRawUTF8()));
        repaint();
    }

    /// Restrict the position of a point
    /// @return true if the point is far enough outside to be deleted
    bool clip(int i, Point<float> &p) const
    {
        const int last = (int)points.size() - 1;
        const bool hide = i != 0 && i != last && (p.y < -1.f || p.y > 2.f);
        // middle of the nearest white key
        p.x = jlimit(0.f, 1.f, (std::floor(p.x * 71) + 0.5f) / 71.f);
        p.y = jlimit(0.f, 1.f, p.y);
        if (i == 0)
            p.x = 0.f;
        if (i == last)
            p.x = points[i].x;
        if (i > 0)
            p.x = jmax(p.x, points[i - 1].x);
        if (i < last)
            p.x = jmin(p.x, points[i + 1].x);
        return hide;
    }

    int find(Point<float> pos, int &insert) const
    {
        float dist = 5;
        int found = -1;
        insert = -1;
        for (int i = 0; i < (int)points.size(); i++)
        {
            const Point<float> p = to_screen(points[i]);
            const float d = jmax(std::abs(pos.x - p.x), std::abs(pos.y - p.y));
            if (d < dist)
            {
                dist = d;
                found = i;
            }
            if (pos.x > p.x)
                insert = i + 1;
        }
        return found;
    }

    void paint(Graphics &g) override
    {
        g.fillAll(Colours::black);
        Path path;
        for (int i = 0; i < (int)points.size(); i++)
        {
            if (i == current && hide_current)
                continue;
            if (path.isEmpty())
                path.startNewSubPath(to_screen(points[i]));
            else
                path.lineTo(to_screen(points[i]));
        }
        g.setColour(rgba(0.5f, 0.5f, 0.5f));
        g.strokePath(path, PathStrokeType(2.f));
        for (int i = 0; i < (int)points.size(); i++)
        {
            if (i == current && hide_current)
                continue;
            g.setColour(i == current ? Colours::red : Colours::white);
            g.fillRect(Rectangle<float>(5, 5).withPosition(to_screen(points[i]) - Point<float>(2, 2)));
        }
    }

    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        int insert;
        current = find(e.position, insert);
        if (current == -1)
        {
            if (points.size() >= limit || insert < 1 || insert >= (int)points.size())
                return;
            Point<float> p = from_screen(e.position);
            points.insert(points.begin() + insert, p);
            clip(insert, p);
            points[insert] = p;
            current = insert;
        }
        changed();
    }

    void mouseDrag(const MouseEvent &e) override
    {
        if (current == -1)
            return;
        Point<float> p = from_screen(e.position);
        hide_current = clip(current, p);
        points[current] = p;
        changed();
    }

    void mouseUp(const MouseEvent &) override
    {
        if (current == -1)
            return;
        if (hide_current)
            points.erase(points.begin() + current);
        current = -1;
        hide_current = false;
        changed();
    }

    void mouseMove(const MouseEvent &e) override
    {
        int insert;
        const bool found = find(e.position, insert) != -1;
        setMouseCursor(found ? MouseCursor::DraggingHandCursor : points.size() < limit ? MouseCursor::CrosshairCursor : MouseCursor::NormalCursor);
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Button with a file name, that opens a file selection window
struct FileButton: public Widget
{
    const Style *style = nullptr;
    Font font{ FontOptions{} };
    File file;
    std::unique_ptr<FileChooser> chooser;

    void create() override
    {
        style = &gui->theme().style("calf-button");
        font = style->font();
    }

    Size request() override
    {
        const int chars = get_int("width_chars", 20) * text_width(font, "0");
        return Size{ has("width") ? get_int("width", 200) : chars + 30, text_height(font) + 20 };
    }
    int entry_param() const override { return -1; }

    void send_configure(const char *key, const char *value) override
    {
        if (get("key") != key)
            return;
        file = File::isAbsolutePath(String::fromUTF8(value)) ? File(String::fromUTF8(value)) : File();
        repaint();
    }

    void paint(Graphics &g) override
    {
        const Rectangle<float> all = getLocalBounds().toFloat(), hole = all.reduced(style->xthickness, style->ythickness);
        const float radius = style->prop("CalfButton::border-radius", 4.f), inner = jmax(0.f, radius - style->xthickness - 1);
        draw_bevel(g, all, radius, -style->prop("CalfButton::inset", 0.2f));
        g.setColour(rgba(0, 0, 0, 0.6f));
        g.fillRoundedRectangle(hole, inner + 1);
        fill_bevel(g, hole.reduced(1), inner, style->colour("bg"), style->prop("CalfButton::bevel", 0.2f));
        g.setColour(style->colour("fg"));
        g.setFont(font);
        g.drawText(file == File() ? String("(None)") : file.getFileName(), getLocalBounds().reduced(15, 0), Justification::centredLeft);
    }

    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        chooser.reset(new FileChooser(utf8(get("title")), file));
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [self = SafePointer<FileButton>(this)](const FileChooser &fc) {
            if (!self || fc.getResult() == File())
                return;
            self->file = fc.getResult();
            free(self->gui->plugin->configure(self->get("key").c_str(), self->file.getFullPathName().toRawUTF8()));
            self->repaint();
        });
    }
};

/// Editable table, like the modulation matrix
struct ListView: public Widget
{
    enum { row_height = 24, header_height = 26, cell_margin = 6 };

    const Style *style = nullptr;
    Font font{ FontOptions{} };
    const table_metadata_iface *table = nullptr;
    const table_column_info *columns = nullptr;
    int ncols = 0;
    std::vector<StringArray> rows;
    std::vector<int> widths;
    int current_row = -1, current_col = -1;
    std::unique_ptr<TextEditor> editor;

    void create() override
    {
        style = &gui->theme().style("calf-treeview");
        font = style->font();
        table = gui->plugin->get_metadata_iface()->get_table_metadata_iface(get("key").c_str());
        if (!table)
            return;
        columns = table->get_table_columns();
        while (columns[ncols].name)
            ncols++;
        set_rows(table->get_table_rows());
    }
    int entry_param() const override { return -1; }

    void set_rows(int count)
    {
        StringArray empty;
        for (int i = 0; i < ncols; i++)
            empty.add(String());
        while ((int)rows.size() < count)
            rows.push_back(empty);
    }

    Size request() override
    {
        widths.clear();
        int total = 0;
        for (int i = 0; i < ncols; i++)
        {
            int w = text_width(font, columns[i].name);
            if (columns[i].type == TCT_ENUM)
                for (int j = 0; columns[i].values[j]; j++)
                    w = jmax(w, text_width(font, String::fromUTF8(columns[i].values[j])));
            widths.push_back(w + 2 * cell_margin);
            total += widths.back();
        }
        return Size{ total, header_height + row_height * (int)rows.size() };
    }

    Rectangle<int> cell(int row, int col) const
    {
        // extra space is shared between columns
        int total = 0, x = 0;
        for (int w : widths)
            total += w;
        const int extra = ncols ? jmax(0, getWidth() - total) / ncols : 0;
        for (int i = 0; i < col; i++)
            x += widths[i] + extra;
        const int w = col == ncols - 1 ? getWidth() - x : widths[col] + extra;
        return row < 0 ? Rectangle<int>(x, 0, w, header_height) : Rectangle<int>(x, header_height + row * row_height, w, row_height);
    }

    void send_configure(const char *key, const char *value) override
    {
        bool is_rows = false;
        int row = -1, col = -1;
        if (!table || !parse_table_key(key, (get("key") + ":").c_str(), is_rows, row, col))
            return;
        const int fixed_rows = table->get_table_rows();
        if (is_rows)
        {
            if (!fixed_rows)
                set_rows(atoi(value));
            gui->queue_layout();
        }
        else if (row >= 0 && col >= 0 && col < ncols && (!fixed_rows || row < fixed_rows))
        {
            set_rows(row + 1);
            rows[row].set(col, String::fromUTF8(value));
        }
        repaint();
    }

    void edited(int row, int col, const String &text)
    {
        const std::string key = get("key") + ":" + std::to_string(row) + "," + std::to_string(col);
        if (char *error = gui->plugin->configure(key.c_str(), text.toRawUTF8()))
        {
            AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon, "Calf", String::fromUTF8(error), {}, this);
            free(error);
        }
        else
            send_configure(key.c_str(), text.toRawUTF8());
    }

    void paint(Graphics &g) override
    {
        const Colour line = style->colour("base", SELECTED);
        // the same as the default for headers in GTK+
        for (int col = 0; col < ncols; col++)
        {
            const Rectangle<int> r = cell(-1, col);
            g.setColour(line);
            g.fillRect(r);
            g.setColour(style->colour("text", SELECTED));
            draw_text_top(g, font, columns[col].name, r.getX() + cell_margin, (r.getHeight() - text_height(font)) / 2);
        }
        String odd = String(style->props.count("GtkTreeView::odd-row-color") ? style->props.at("GtkTreeView::odd-row-color") : "").unquoted();
        const Colour base = style->colour("base"), odd_colour = odd.isEmpty() ? base : Colour(0xff000000 | (uint32)odd.substring(1).getHexValue32());
        for (int row = 0; row < (int)rows.size(); row++)
        {
            for (int col = 0; col < ncols; col++)
            {
                const Rectangle<int> r = cell(row, col);
                const bool selected = row == current_row;
                g.setColour(selected ? style->colour("base", SELECTED) : row & 1 ? odd_colour : base);
                g.fillRect(r);
                g.setColour(line);
                g.fillRect(r.withLeft(r.getRight() - 1));
                g.fillRect(r.withTop(r.getBottom() - 1));
                g.setColour(style->colour("text", selected ? SELECTED : NORMAL));
                Graphics::ScopedSaveState save(g);
                g.reduceClipRegion(r.reduced(2, 0));
                draw_text_top(g, font, rows[row][col], r.getX() + cell_margin, r.getY() + (r.getHeight() - text_height(font)) / 2);
            }
        }
    }

    void mouseDown(const MouseEvent &e) override
    {
        editor.reset();
        current_row = current_col = -1;
        for (int row = 0; row < (int)rows.size(); row++)
            for (int col = 0; col < ncols; col++)
                if (cell(row, col).contains(e.getPosition()))
                {
                    current_row = row;
                    current_col = col;
                }
        repaint();
        if (current_row >= 0 && e.mods.isLeftButtonDown())
            edit(current_row, current_col);
    }

    void edit(int row, int col)
    {
        const table_column_info &info = columns[col];
        if (info.type == TCT_LABEL)
            return;
        if (info.type == TCT_ENUM)
        {
            PopupMenu menu;
            for (int i = 0; info.values[i]; i++)
                menu.addItem(i + 1, String::fromUTF8(info.values[i]), true, rows[row][col] == String::fromUTF8(info.values[i]));
            menu.setLookAndFeel(&getLookAndFeel());
            menu.showMenuAsync(PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(cell(row, col))).withParentComponent(nullptr).withDeletionCheck(*this),
                [self = SafePointer<ListView>(this), row, col](int result) {
                    if (self && result > 0)
                        self->edited(row, col, String::fromUTF8(self->columns[col].values[result - 1]));
                });
            return;
        }
        editor.reset(new TextEditor);
        editor->setFont(font);
        editor->setText(rows[row][col], false);
        addAndMakeVisible(*editor);
        editor->setBounds(cell(row, col));
        editor->selectAll();
        auto close = [this](bool accept) {
            MessageManager::callAsync([self = SafePointer<ListView>(this), old = SafePointer<TextEditor>(editor.get()), accept] {
                if (!self || !old || self->editor.get() != old.getComponent())
                    return;
                const String text = old->getText();
                self->editor.reset();
                if (accept)
                    self->edited(self->current_row, self->current_col, text);
            });
        };
        editor->onReturnKey = [close] { close(true); };
        editor->onEscapeKey = [close] { close(false); };
        editor->onFocusLost = [close] { close(false); };
        editor->grabKeyboardFocus();
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

std::unique_ptr<Widget> create_control(const String &element)
{
    if (element == "label")
        return std::make_unique<Label>();
    if (element == "value")
        return std::make_unique<Value>();
    if (element == "vumeter")
        return std::make_unique<VUMeter>();
    if (element == "led")
        return std::make_unique<Led>();
    if (element == "meterscale")
        return std::make_unique<MeterScale>();
    if (element == "knob")
        return std::make_unique<Knob>();
    if (element == "hscale")
        return std::make_unique<Fader>(true);
    if (element == "vscale")
        return std::make_unique<Fader>(false);
    if (element == "toggle")
        return std::make_unique<Toggle>();
    if (element == "tap")
        return std::make_unique<TapButton>();
    if (element == "button")
        return std::make_unique<PushButton>();
    if (element == "combo")
        return std::make_unique<Combo>();
    if (element == "keyboard")
        return std::make_unique<Keyboard>();
    if (element == "curve")
        return std::make_unique<Curve>();
    if (element == "filechooser")
        return std::make_unique<FileButton>();
    if (element == "listview")
        return std::make_unique<ListView>();
    return nullptr;
}

};
