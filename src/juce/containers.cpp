/* Calf DSP Library
 * JUCE user interface - container widgets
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

using namespace juce;

namespace calf_juce {

/// Container with any number of children
struct Container: public Widget
{
    std::vector<std::unique_ptr<Widget>> children;

    Container() { setInterceptsMouseClicks(false, true); }
    int border() const { return get_int("border", 0); }
    bool add(std::unique_ptr<Widget> child) override
    {
        addAndMakeVisible(*child);
        children.push_back(std::move(child));
        return true;
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Equivalent of GtkHBox and GtkVBox
struct Box: public Container
{
    const bool vertical;
    Box(bool _vertical) : vertical(_vertical) {}

    // extents along the box, and across it
    int along(Size s) const { return vertical ? s.h : s.w; }
    int across(Size s) const { return vertical ? s.w : s.h; }

    Size request() override
    {
        const int n = (int)children.size();
        int length = 0, thickness = 0;
        for (auto &c : children)
        {
            const Size s = c->measure();
            length = get_int("homogeneous") >= 1 ? jmax(length, along(s)) : length + along(s);
            thickness = jmax(thickness, across(s));
        }
        if (get_int("homogeneous") >= 1)
            length *= n;
        length += jmax(0, n - 1) * get_int("spacing", 2) + 2 * border();
        thickness += 2 * border();
        return vertical ? Size{ thickness, length } : Size{ length, thickness };
    }

    void place(Rectangle<int> area) override
    {
        setBounds(area);
        int remaining = (int)children.size();
        if (!remaining)
            return;
        const int spacing = get_int("spacing", 2);
        const bool homogeneous = get_int("homogeneous") >= 1, expand = get_int("expand", 1) != 0, fill = get_int("fill", 1) != 0;
        const Size size{ getWidth(), getHeight() };
        const int thickness = jmax(1, across(size) - 2 * border());

        // the space to be divided equally between children
        int space = 0;
        if (homogeneous)
            space = along(size) - 2 * border() - (remaining - 1) * spacing;
        else if (expand)
            space = along(size) - along(req);
        const int share = space / remaining;

        int pos = border();
        for (auto &c : children)
        {
            int slot = homogeneous ? 0 : along(c->req);
            if (homogeneous || expand)
            {
                // the last one gets what's left after rounding
                slot += remaining == 1 ? space : share;
                space -= share;
                remaining--;
            }
            const int length = fill ? jmax(1, slot) : along(c->req);
            const int start = pos + (slot - length) / 2;
            c->place(vertical ? Rectangle<int>(border(), start, thickness, length) : Rectangle<int>(start, border(), length, thickness));
            pos += slot + spacing;
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Equivalent of GtkTable
struct Table: public Container
{
    struct Line
    {
        int req = 0, alloc = 0;
        bool expand = false, shrink = true, empty = true, need_expand = false, need_shrink = true;
    };
    /// Position of a child in one dimension
    struct Attach
    {
        int from, to, pad, req;
        bool expand, shrink, fill;
    };
    std::vector<Line> cols, rows;

    static Attach attach(const Widget &w, bool x)
    {
        Attach a;
        const int shrink = w.get_int(x ? "shrink-x" : "shrink-y", 0);
        a.from = jmax(0, w.get_int(x ? "attach-x" : "attach-y"));
        a.to = a.from + jmax(1, w.get_int(x ? "attach-w" : "attach-h", 1));
        a.pad = w.get_int(x ? "pad-x" : "pad-y", 2);
        a.shrink = shrink != 0;
        a.fill = w.get_int(x ? "fill-x" : "fill-y", !shrink) != 0;
        a.expand = w.get_int(x ? "expand-x" : "expand-y", !shrink) != 0;
        a.req = x ? w.req.w : w.req.h;
        return a;
    }
    std::vector<Attach> attachments(bool x) const
    {
        std::vector<Attach> result;
        for (auto &c : children)
            result.push_back(attach(*c, x));
        return result;
    }
    bool homogeneous() const { return get_int("homogeneous") > 0; }
    int spacing(bool x) const { return get_int(x ? "spacing-x" : "spacing-y", 2); }

    int request_lines(std::vector<Line> &lines, int count, bool x)
    {
        const std::vector<Attach> items = attachments(x);
        for (auto &a : items)
            count = jmax(count, a.to);
        lines.assign(jmax(1, count), Line());
        for (auto &a : items)
        {
            if (a.to - a.from == 1)
            {
                lines[a.from].req = jmax(lines[a.from].req, a.req + 2 * a.pad);
                lines[a.from].expand |= a.expand;
            }
        }
        auto equalize = [&] {
            if (!homogeneous())
                return;
            int size = 0;
            for (auto &l : lines)
                size = jmax(size, l.req);
            for (auto &l : lines)
                l.req = size;
        };
        equalize();
        for (auto &a : items)
        {
            if (a.to - a.from == 1)
                continue;
            int size = (a.to - a.from - 1) * spacing(x), nexpand = 0;
            for (int i = a.from; i < a.to; i++)
            {
                size += lines[i].req;
                nexpand += lines[i].expand;
            }
            int missing = a.req + 2 * a.pad - size;
            if (missing <= 0)
                continue;
            const bool force = nexpand == 0;
            if (force)
                nexpand = a.to - a.from;
            for (int i = a.from; i < a.to; i++)
            {
                if (!force && !lines[i].expand)
                    continue;
                const int extra = missing / nexpand--;
                lines[i].req += extra;
                missing -= extra;
            }
        }
        equalize();
        int total = 2 * border() + ((int)lines.size() - 1) * spacing(x);
        for (auto &l : lines)
            total += l.req;
        return total;
    }

    Size request() override
    {
        for (auto &c : children)
            c->measure();
        const int w = request_lines(cols, get_int("cols", 1), true);
        return Size{ w, request_lines(rows, get_int("rows", 1), false) };
    }

    void allocate_lines(std::vector<Line> &lines, int size, bool x)
    {
        const std::vector<Attach> items = attachments(x);
        const int n = (int)lines.size();
        size -= 2 * border();
        for (auto &l : lines)
        {
            const int r = l.req;
            l = Line();
            l.req = l.alloc = r;
        }
        for (auto &a : items)
        {
            if (a.to - a.from == 1)
            {
                Line &l = lines[a.from];
                l.expand |= a.expand;
                l.shrink &= a.shrink;
                l.empty = false;
            }
        }
        for (auto &a : items)
        {
            if (a.to - a.from == 1)
                continue;
            bool any_expand = false, all_shrink = true;
            for (int i = a.from; i < a.to; i++)
            {
                lines[i].empty = false;
                any_expand |= lines[i].expand;
                all_shrink &= lines[i].shrink;
            }
            for (int i = a.from; i < a.to; i++)
            {
                if (a.expand && !any_expand)
                    lines[i].need_expand = true;
                if (!a.shrink && all_shrink)
                    lines[i].need_shrink = false;
            }
        }
        int nexpand = 0, nshrink = 0;
        for (auto &l : lines)
        {
            if (l.empty)
                l.expand = l.shrink = false;
            else
            {
                l.expand |= l.need_expand;
                l.shrink &= l.need_shrink;
            }
            nexpand += l.expand;
            nshrink += l.shrink;
        }

        if (homogeneous())
        {
            if (nexpand || children.empty())
            {
                int space = size - (n - 1) * spacing(x);
                for (int i = 0; i < n; i++)
                {
                    const int share = space / (n - i);
                    lines[i].alloc = jmax(1, share);
                    space -= share;
                }
            }
            return;
        }
        int used = (n - 1) * spacing(x);
        for (auto &l : lines)
            used += l.req;
        if (used < size)
        {
            int space = size - used;
            for (auto &l : lines)
            {
                if (!l.expand)
                    continue;
                const int share = space / nexpand--;
                l.alloc += share;
                space -= share;
            }
        }
        int excess = used - size;
        while (nshrink > 0 && excess > 0)
        {
            int left = nshrink;
            for (auto &l : lines)
            {
                if (!l.shrink)
                    continue;
                const int before = l.alloc;
                l.alloc = jmax(1, l.alloc - excess / left--);
                excess -= before - l.alloc;
                if (l.alloc < 2)
                {
                    nshrink--;
                    l.shrink = false;
                }
                if (!left)
                    break;
            }
        }
    }

    Range<int> child_range(const std::vector<Line> &lines, const Attach &a, bool x) const
    {
        int pos = border(), space = (a.to - a.from - 1) * spacing(x);
        for (int i = 0; i < a.from; i++)
            pos += lines[i].alloc + spacing(x);
        for (int i = a.from; i < a.to; i++)
            space += lines[i].alloc;
        const int size = a.fill ? jmax(1, space - 2 * a.pad) : a.req;
        return Range<int>::withStartAndLength(pos + (space - size) / 2, size);
    }

    void place(Rectangle<int> area) override
    {
        setBounds(area);
        allocate_lines(cols, getWidth(), true);
        allocate_lines(rows, getHeight(), false);
        for (auto &c : children)
        {
            const Range<int> h = child_range(cols, attach(*c, true), true), v = child_range(rows, attach(*c, false), false);
            c->place(Rectangle<int>(h.getStart(), v.getStart(), h.getLength(), v.getLength()));
        }
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Equivalent of GtkAlignment
struct Align: public Container
{
    bool add(std::unique_ptr<Widget> child) override
    {
        return children.empty() && Container::add(std::move(child));
    }

    Size request() override
    {
        const Size s = children.empty() ? Size() : children[0]->measure();
        return Size{ s.w + 2 * border(), s.h + 2 * border() };
    }

    void place(Rectangle<int> area) override
    {
        setBounds(area);
        if (children.empty())
            return;
        auto span = [this](int size, int needed, float align, float scale) {
            size = jmax(1, size - 2 * border());
            const int used = size > needed ? (int)(needed * (1.f - scale) + size * scale) : size;
            return Range<int>::withStartAndLength(border() + (int)(align * (size - used)), used);
        };
        const Range<int> h = span(getWidth(), children[0]->req.w, get_float("align-x", 0.5f), get_float("scale-x", 0.f));
        const Range<int> v = span(getHeight(), children[0]->req.h, get_float("align-y", 0.5f), get_float("scale-y", 0.f));
        children[0]->place(Rectangle<int>(h.getStart(), v.getStart(), h.getLength(), v.getLength()));
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct Frame: public Container
{
    const Style *style = nullptr;
    /// Size of the label that is used in layout calculations
    Size label_size;

    void create() override
    {
        style = &gui->theme().style("calf-frame");
        const Font font = style->font();
        label_size = Size{ text_width(font, get("label")), text_height(font) };
        setPaintingIsUnclipped(false);
    }

    bool add(std::unique_ptr<Widget> child) override
    {
        return children.empty() && Container::add(std::move(child));
    }

    Size request() override
    {
        Size s = children.empty() ? Size() : children[0]->measure();
        s.w = jmax(s.w, label_size.w + 6);
        s.h += jmax(0, label_size.h - style->ythickness);
        return Size{ s.w + 2 * (border() + style->xthickness), s.h + 2 * (border() + style->ythickness) };
    }

    void place(Rectangle<int> area) override
    {
        setBounds(area);
        if (children.empty())
            return;
        const int x = border() + style->xthickness, y = border() + jmax(label_size.h, style->ythickness);
        children[0]->place(Rectangle<int>(x, y, jmax(1, getWidth() - 2 * x), jmax(1, getHeight() - y - border() - style->ythickness)));
    }

    void paint(Graphics &g) override
    {
        const float w = getWidth(), h = getHeight(), pad = style->xthickness, m = 0.5f, text_pad = 4.f, size = 10.f;
        const float r = style->prop("CalfFrame::border-radius", 4.f), pi = MathConstants<float>::pi;
        const Font font = sans_font(size);
        const String label = String::fromUTF8(get("label").c_str());

        g.setColour(style->colour("text"));
        draw_text(g, font, label, r + text_pad + m, size - 2 + m);

        const float label_width = text_ink(font, label).getWidth() + text_pad * 2;
        Path path;
        add_arc(path, r + m, r + pad + m, r, pi, 1.5f * pi);
        path.startNewSubPath(r + label_width + m, pad + m);
        path.lineTo(w - r - m, pad + m);
        add_arc(path, w - r - m, r + pad + m, r, 1.5f * pi, 2 * pi, false);
        add_arc(path, w - r - m, h - r - m, r, 0, 0.5f * pi, false);
        add_arc(path, r + m, h - r - m, r, 0.5f * pi, pi, false);
        path.lineTo(m, r + pad + m);
        g.setColour(style->colour("fg"));
        g.strokePath(path, PathStrokeType(1.f));
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct Notebook: public Container
{
    const Style *style = nullptr;
    Font font{ FontOptions{} };
    int page = 0;
    /// Horizontal extents of tab labels
    std::vector<Range<int>> tabs;
    enum { label_height = 19 };

    void create() override
    {
        style = &gui->theme().style("calf-notebook");
        font = style->font();
        setInterceptsMouseClicks(true, true);
        if (param_no >= 0)
            page = (int)param_value(param_no);
    }

    void created() override { show_page(); }

    bool add(std::unique_ptr<Widget> child) override
    {
        addChildComponent(*child);
        children.push_back(std::move(child));
        return true;
    }

    String title(int i) const { return String::fromUTF8(children[i]->get("page").c_str()); }
    int bar_height() const { return label_height + 2 * style->ythickness; }
    int content_top() const { return text_height(font) + 20 + style->ythickness; }

    void show_page()
    {
        for (int i = 0; i < (int)children.size(); i++)
            children[i]->setVisible(i == page);
        repaint();
    }

    Size request() override
    {
        Size s;
        for (auto &c : children)
        {
            const Size cs = c->measure();
            s = Size{ jmax(s.w, cs.w), jmax(s.h, cs.h) };
        }
        tabs.clear();
        int x = style->xthickness + 3;
        for (int i = 0; i < (int)children.size(); i++)
        {
            const int w = text_width(font, title(i));
            tabs.push_back(Range<int>::withStartAndLength(x, w));
            x += w + 2 * style->xthickness + 4;
        }
        return Size{ s.w + 2 * (border() + style->xthickness), s.h + 2 * border() + content_top() + style->ythickness };
    }

    void place(Rectangle<int> area) override
    {
        setBounds(area);
        const int x = border() + style->xthickness, y = border() + content_top();
        for (auto &c : children)
            c->place(Rectangle<int>(x, y, jmax(1, getWidth() - 2 * x), jmax(1, getHeight() - y - border() - style->ythickness)));
    }

    void set() override
    {
        if (param_no < 0 || page == (int)param_value(param_no))
            return;
        page = (int)param_value(param_no);
        show_page();
    }

    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown() || e.y >= bar_height())
            return;
        for (int i = 0; i < (int)tabs.size(); i++)
        {
            if (i == page || !tabs[i].expanded(style->xthickness).contains(e.x))
                continue;
            page = i;
            show_page();
            if (param_no >= 0)
                gui->set_param_value(param_no, page);
            break;
        }
    }

    void paint(Graphics &g) override
    {
        const int w = getWidth(), h = getHeight(), tx = style->xthickness, bh = bar_height();
        const float alpha = style->prop("CalfNotebook::background-alpha", 0.5f);
        const Colour base = style->colour("base");
        for (int i = 0; i < (int)tabs.size(); i++)
        {
            const Rectangle<int> tab(tabs[i].getStart() - tx, 0, tabs[i].getLength() + 2 * tx, bh);
            g.setColour(base.withAlpha(i == page ? alpha : alpha / 2));
            g.fillRect(tab);
            if (i == page)
            {
                const Rectangle<int> light = tab.reduced(2, 0);
                g.setColour(style->colour("bg"));
                g.fillRect(light.withY(2).withHeight(2));
                g.setColour(rgba(0, 0, 0, 0.5f));
                g.fillRect(light.withY(1).withHeight(1));
                g.setColour(rgba(1, 1, 1, 0.3f));
                g.fillRect(light.withY(4).withHeight(1));
            }
            g.setColour(style->colour("fg", i == page ? NORMAL : ACTIVE));
            draw_text_top(g, font, title(i), tabs[i].getStart(), style->ythickness + (label_height - text_height(font)) / 2);
        }

        const Rectangle<int> body = getLocalBounds().withTop(bh);
        g.setColour(base.withAlpha(alpha));
        g.fillRect(body);
        ColourGradient grad = ColourGradient::vertical(rgba(0, 0, 0, 0.3f), bh, rgba(1, 1, 1, 0.2f), h - bh);
        grad.addColour(0.5, rgba(0.5f, 0.5f, 0.5f, 0));
        g.setGradientFill(grad);
        g.drawRect(body, 1);

        const Image screw = gui->theme().image("notebook_screw");
        const int sw = screw.getWidth(), sh = screw.getHeight();
        g.setOpacity(1.f);
        g.drawImageAt(screw, 0, bh);
        g.drawImageAt(screw, w - sw, bh);
        g.drawImageAt(screw, 0, h - sh);
        g.drawImageAt(screw, w - sw, h - sh);
    }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

std::unique_ptr<Widget> create_container(const String &element)
{
    if (element == "hbox")
        return std::make_unique<Box>(false);
    if (element == "vbox")
        return std::make_unique<Box>(true);
    if (element == "table")
        return std::make_unique<Table>();
    if (element == "align")
        return std::make_unique<Align>();
    if (element == "frame")
        return std::make_unique<Frame>();
    if (element == "notebook")
        return std::make_unique<Notebook>();
    return nullptr;
}

};
