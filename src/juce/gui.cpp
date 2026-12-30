/* Calf DSP Library
 * JUCE user interface - GUI built from XML description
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

#include <config.h>
#include "gui.h"

using namespace juce;
using namespace calf_plugins;

namespace calf_juce {

////////////////////////////////////////////////////////////////////////////////////////////////////

std::string Widget::get(const char *name) const
{
    auto i = attribs.find(name);
    return i == attribs.end() ? std::string() : i->second;
}

int Widget::get_int(const char *name, int def_value) const
{
    const std::string v = get(name);
    if (v.empty() || v.find_first_not_of("-+0123456789") != std::string::npos)
        return def_value;
    return atoi(v.c_str());
}

float Widget::get_float(const char *name, float def_value) const
{
    const std::string v = get(name);
    if (v.empty() || v.find_first_not_of("-+0123456789.") != std::string::npos)
        return def_value;
    return String(v).getFloatValue();
}

std::vector<double> Widget::get_vector(const char *name, const std::string &def_value) const
{
    std::vector<double> result;
    StringArray tokens;
    tokens.addTokens(String(has(name) ? get(name) : def_value), " ", "");
    tokens.removeEmptyStrings();
    for (const auto &t : tokens)
        result.push_back(t.getDoubleValue());
    return result;
}

const parameter_properties &Widget::props(int param) const
{
    return *gui->plugin->get_metadata_iface()->get_param_props(param);
}

float Widget::param_value(int param) const
{
    return gui->plugin->get_param_value(param);
}

Size Widget::measure()
{
    req = request();
    return req;
}

void Widget::mouseDown(const MouseEvent &e)
{
    if (e.mods.isMiddleButtonDown() && entry_param() >= 0)
        gui->show_entry(entry_param(), e.getEventRelativeTo(gui).getPosition());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Makes popup menus and the text entry follow the theme
struct ThemeLookAndFeel: public LookAndFeel_V4
{
    Font menu_font;
    ThemeLookAndFeel(const Theme &theme)
    : menu_font(theme.style("calf-menu").font())
    {
        const Style &menu = theme.style("calf-menu"), &entry = theme.style("calf-entry");
        setDefaultSansSerifTypeface(menu_font.getTypefacePtr());
        setColour(PopupMenu::backgroundColourId, menu.colour("bg"));
        setColour(PopupMenu::textColourId, menu.colour("fg"));
        setColour(PopupMenu::headerTextColourId, menu.colour("fg"));
        setColour(PopupMenu::highlightedBackgroundColourId, menu.colour("bg", SELECTED));
        setColour(PopupMenu::highlightedTextColourId, menu.colour("fg", SELECTED));
        setColour(TextEditor::backgroundColourId, entry.colour("base"));
        setColour(TextEditor::textColourId, entry.colour("text"));
        setColour(TextEditor::highlightColourId, entry.colour("base", SELECTED));
        setColour(TextEditor::highlightedTextColourId, entry.colour("text", SELECTED));
        setColour(TextEditor::outlineColourId, entry.colour("text"));
        setColour(TextEditor::focusedOutlineColourId, entry.colour("text"));
        setColour(CaretComponent::caretColourId, entry.colour("text"));
    }
    Font getPopupMenuFont() override { return menu_font; }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Themes may be renamed or removed, and the configuration would still refer to them
static File find_theme(const std::string &name)
{
    const File styles(PKGLIBDIR "styles"), dir = styles.getChildFile(String::fromUTF8(name.c_str()));
    return dir.getChildFile("gtk.rc").existsAsFile() ? dir : styles.getChildFile("Calf_Default");
}

Gui::Gui(plugin_ctl_iface *_plugin, const std::set<std::string> &_conditions)
: config(Config::load())
, look(find_theme(config.style))
, look_and_feel(new ThemeLookAndFeel(look))
, plugin(_plugin)
, conditions(_conditions)
, chosen_scale(config.scale)
{
    setLookAndFeel(look_and_feel.get());
    setOpaque(true);
    const plugin_metadata_iface *md = plugin->get_metadata_iface();
    read_serials.resize(md->get_param_count());
    for (int i = 0; i < md->get_param_count(); i++)
        param_names[md->get_param_props(i)->short_name] = i;
}

Gui::~Gui()
{
    PopupMenu::dismissAllActiveMenus();
    entry.reset();
    top.reset();
    setLookAndFeel(nullptr);
}

bool Gui::create(const char *text)
{
    std::unique_ptr<XmlElement> xml = parseXML(String::fromUTF8(text));
    if (!xml)
        return false;
    top = build(*xml);
    if (!top)
        return false;
    addAndMakeVisible(*top);
    top->addMouseListener(this, true);
    last_status_serial = plugin->send_status_updates(this, 0);
    Size size = minimum_size();
    setSize(size.w, size.h);
    return true;
}

std::unique_ptr<Widget> Gui::build(const XmlElement &xml)
{
    std::unique_ptr<Widget> widget = create_container(xml.getTagName());
    if (!widget)
        widget = create_control(xml.getTagName());
    if (!widget)
        widget = create_graph(xml.getTagName());
    if (!widget)
    {
        fprintf(stderr, "Calf: unexpected element '%s' in GUI definition\n", xml.getTagName().toRawUTF8());
        return nullptr;
    }
    widget->gui = this;
    for (int i = 0; i < xml.getNumAttributes(); i++)
        widget->attribs[xml.getAttributeName(i).toStdString()] = xml.getAttributeValue(i).toStdString();
    if (widget->has("param"))
        widget->param_no = param_by_name(widget->get("param"));
    widget->create();
    build_children(xml, *widget);
    widget->created();
    widget->set();
    widgets.push_back(widget.get());
    if (widget->param_no != -1)
        attach(widget->param_no, widget.get());
    return widget;
}

void Gui::build_children(const XmlElement &xml, Widget &parent)
{
    for (const auto *child : xml.getChildIterator())
    {
        if (child->isTextElement())
            continue;
        if (child->hasTagName("if"))
        {
            String cond = child->getStringAttribute("cond");
            const bool expected = !cond.startsWithChar('!');
            if ((conditions.count(cond.trimCharactersAtStart("!").toStdString()) != 0) == expected)
                build_children(*child, parent);
            continue;
        }
        if (std::unique_ptr<Widget> widget = build(*child))
        {
            Widget *w = widget.get();
            if (parent.add(std::move(widget)))
                continue;
            fprintf(stderr, "Calf: element '%s' can't be used here\n", child->getTagName().toRawUTF8());
            // the parent has destroyed it
            widgets.erase(std::remove(widgets.begin(), widgets.end(), w), widgets.end());
            for (auto i = param_widgets.begin(); i != param_widgets.end();)
                i = i->second == w ? param_widgets.erase(i) : std::next(i);
        }
    }
}

int Gui::param_by_name(const std::string &name) const
{
    auto i = param_names.find(name);
    if (i != param_names.end())
        return i->second;
    fprintf(stderr, "Calf: unknown parameter '%s' in GUI definition\n", name.c_str());
    return -1;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void Gui::set_param_value(int param, float value)
{
    plugin->set_param_value(param, value);
    refresh(param);
}

void Gui::refresh(int param)
{
    auto range = param_widgets.equal_range(param);
    for (auto i = range.first; i != range.second; ++i)
        i->second->set();
}

void Gui::refresh()
{
    for (Widget *w : widgets)
        w->set();
    plugin->send_configures(this);
    last_status_serial = plugin->send_status_updates(this, last_status_serial);
}

void Gui::on_idle()
{
    for (int i = 0; i < (int)read_serials.size(); i++)
    {
        const int serial = plugin->get_write_serial(i);
        if (serial - read_serials[i] > 0)
        {
            read_serials[i] = serial;
            refresh(i);
        }
    }
    for (Widget *w : widgets)
    {
        if (w->param_no != -1 && (w->props().flags & PF_PROP_OUTPUT))
            w->set();
        w->on_idle();
    }
    last_status_serial = plugin->send_status_updates(this, last_status_serial);

    if (layout_pending)
    {
        layout_pending = false;
        const Size size = minimum_size();
        if (size.w > getWidth() || size.h > getHeight())
        {
            setSize(jmax(size.w, getWidth()), jmax(size.h, getHeight()));
            if (on_size_change)
                on_size_change();
        }
        else
            resized();
    }
}

void Gui::send_configure(const char *key, const char *value)
{
    for (Widget *w : widgets)
        w->send_configure(key, value);
}

void Gui::send_status(const char *key, const char *value)
{
    for (Widget *w : widgets)
        w->send_status(key, value);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void Gui::show_entry(int param, Point<int> position)
{
    if (entry)
    {
        // another click closes it
        entry.reset();
        return;
    }
    const parameter_properties &props = *plugin->get_metadata_iface()->get_param_props(param);
    if (props.flags & PF_PROP_OUTPUT)
        return;
    const Font font = look.style("calf-entry").font();
    entry.reset(new TextEditor);
    entry->setFont(font);
    entry->setText(String::fromUTF8(props.to_string(plugin->get_param_value(param)).c_str()), false);
    const int width = jmin(getWidth(), jmax(60, text_width(font, "0") * props.get_char_count() + 16)), height = text_height(font) + 10;
    addAndMakeVisible(*entry);
    entry->setBounds(Rectangle<int>(position.x, position.y, width, height).constrainedWithin(getLocalBounds()));
    entry->selectAll();

    // the entry can't be destroyed from its own callbacks
    auto close = [this] {
        MessageManager::callAsync([self = SafePointer<Gui>(this), old = SafePointer<TextEditor>(entry.get())] {
            if (self && old && self->entry.get() == old.getComponent())
                self->entry.reset();
        });
    };
    entry->onEscapeKey = close;
    entry->onFocusLost = close;
    entry->onReturnKey = [this, param, close] {
        const parameter_properties &props = *plugin->get_metadata_iface()->get_param_props(param);
        const float value = props.string_to_value(entry->getText().toRawUTF8());
        set_param_value(param, jlimit(jmin(props.min, props.max), jmax(props.min, props.max), value));
        close();
    };
    entry->grabKeyboardFocus();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void Gui::mouseDown(const MouseEvent &e)
{
    if (!e.mods.isRightButtonDown() || e.mods.isLeftButtonDown())
        return;
    // text entries have a menu of their own
    for (Component *c = e.eventComponent; c; c = c->getParentComponent())
        if (dynamic_cast<TextEditor *>(c))
            return;
    show_scale_menu();
}

void Gui::show_scale_menu()
{
    PopupMenu menu;
    menu.addSectionHeader("Interface size");
    menu.addItem(1, "Same as host (" + String(host_scale) + "%)", true, chosen_scale == 0);
    menu.addSeparator();
    for (int percent : { 75, 100, 125, 150, 175, 200 })
        menu.addItem(percent, String(percent) + "%", true, chosen_scale == percent);
    menu.setLookAndFeel(&getLookAndFeel());
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(this).withMousePosition().withDeletionCheck(*this),
        [self = SafePointer<Gui>(this)](int result) {
            if (self && result > 0 && self->on_scale_choice)
                self->on_scale_choice(result == 1 ? 0 : result);
        });
}

void Gui::scale_changed()
{
    entry.reset();
    for (Widget *w : widgets)
    {
        w->resized();
        w->set();
    }
    repaint();
}

static const int margin_x = 15, margin_y = 5;

int Gui::ear_width() const
{
    return config.rack_ears ? jmax(look.image("side_nw").getWidth(), look.image("side_sw").getWidth()) : 0;
}

Size Gui::minimum_size()
{
    Size size = top->measure();
    size.w += 2 * (margin_x + ear_width());
    size.h += 2 * margin_y;
    if (config.rack_ears)
    {
        size.h = jmax(size.h, look.image("side_nw").getHeight() + look.image("side_sw").getHeight());
        size.h = jmax(size.h, look.image("side_ne").getHeight() + look.image("side_se").getHeight());
    }
    return size;
}

void Gui::resized()
{
    background = Image();
    if (!top)
        return;
    top->measure();
    top->place(getLocalBounds().reduced(margin_x + ear_width(), margin_y));
}

static void draw_tiled(Graphics &g, const Theme &theme, const char *style, Rectangle<int> area, Point<int> origin)
{
    const Image image = theme.image(theme.style(style).bg_pixmap);
    if (image.isValid())
        g.setTiledImageFill(image, origin.x, origin.y, 1.f);
    else
        g.setColour(theme.style(style).colour("bg"));
    g.fillRect(area);
}

void Gui::paint(Graphics &g)
{
    // Always prepared in the original size, because enlarged tiles would have visible edges
    if (background.isNull())
    {
        background = Image(Image::RGB, jmax(1, getWidth()), jmax(1, getHeight()), true, SoftwareImageType());
        Graphics bg(background);
        draw_background(bg);
    }
    g.setOpacity(1.f);
    g.drawImageAt(background, 0, 0);
}

void Gui::draw_background(Graphics &g) const
{
    Rectangle<int> area = getLocalBounds();
    if (const int ear = ear_width())
    {
        const Rectangle<int> left = area.removeFromLeft(ear), right = area.removeFromRight(ear);
        draw_tiled(g, look, "calf-plugin-left", left, left.getPosition());
        draw_tiled(g, look, "calf-plugin-right", right, right.getPosition());
        g.setOpacity(1.f);
        g.drawImageAt(look.image("side_nw"), left.getX(), 0);
        g.drawImageAt(look.image("side_sw"), left.getX(), getHeight() - look.image("side_sw").getHeight());
        g.drawImageAt(look.image("side_ne"), right.getX(), 0);
        g.drawImageAt(look.image("side_se"), right.getX(), getHeight() - look.image("side_se").getHeight());
    }
    draw_tiled(g, look, "calf-plugin", area, {});
}

};
