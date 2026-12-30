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

#ifndef CALF_JUCE_GUI_H
#define CALF_JUCE_GUI_H

#include "drawing.h"
#include <map>
#include <set>

namespace calf_juce {

class Gui;

struct Size
{
    int w = 0, h = 0;
};

/// Base class for everything that is created from an XML element.
/// Sizes are negotiated like in GTK+ 2, as GUI definitions depend on it: first the widgets are asked for
/// their minimum sizes, and then they're given the space, possibly more than they asked for.
class Widget: public juce::Component
{
public:
    std::map<std::string, std::string> attribs;
    Gui *gui = nullptr;
    /// Parameter number, or -1
    int param_no = -1;
    /// Result of the last measure() call
    Size req;

    /// Called after attributes and param_no are set
    virtual void create() {}
    /// Called after all the child elements were added
    virtual void created() {}
    virtual bool add(std::unique_ptr<Widget>) { return false; }
    /// Update the widget from parameter values
    virtual void set() {}
    /// Called about 30 times a second
    virtual void on_idle() {}
    virtual void send_configure(const char *key, const char *value) {}
    virtual void send_status(const char *key, const char *value) {}
    /// Parameter to be edited by the text entry that appears after middle click
    virtual int entry_param() const { return param_no; }

    Size measure();
    virtual void place(juce::Rectangle<int> area) { setBounds(area); }

    bool has(const char *name) const { return attribs.count(name) != 0; }
    std::string get(const char *name) const;
    int get_int(const char *name, int def_value = 0) const;
    float get_float(const char *name, float def_value = 0.f) const;
    std::vector<double> get_vector(const char *name, const std::string &def_value) const;
    const calf_plugins::parameter_properties &props() const { return props(param_no); }
    const calf_plugins::parameter_properties &props(int param) const;
    float param_value(int param) const;

    void mouseDown(const juce::MouseEvent &e) override;
protected:
    virtual Size request() = 0;
};

/// GUI of a single plugin, including the decorations
class Gui: public juce::Component,
           public calf_plugins::send_configure_iface, public calf_plugins::send_updates_iface
{
    Config config;
    Theme look;
    std::unique_ptr<juce::LookAndFeel> look_and_feel;
    std::unique_ptr<Widget> top;
    std::unique_ptr<juce::TextEditor> entry;
    std::vector<Widget *> widgets;
    std::map<std::string, int> param_names;
    std::multimap<int, Widget *> param_widgets;
    std::vector<int> read_serials;
    int last_status_serial = 0;
    bool layout_pending = false;
    juce::Image background;

    std::unique_ptr<Widget> build(const juce::XmlElement &xml);
    void build_children(const juce::XmlElement &xml, Widget &parent);
    int ear_width() const;
    void draw_background(juce::Graphics &g) const;
public:
    calf_plugins::plugin_ctl_iface *const plugin;
    std::set<std::string> conditions;
    /// Called when the GUI needs a different window size
    std::function<void()> on_size_change;
    /// Called when a new scale (in percent, 0 = set by the host) is chosen from the menu
    std::function<void(int)> on_scale_choice;
    /// Scale from the configuration file or from the menu
    int chosen_scale = 0;
    /// Scale requested by the host, in percent
    int host_scale = 100;

    Gui(calf_plugins::plugin_ctl_iface *_plugin, const std::set<std::string> &_conditions);
    ~Gui() override;
    /// @return false if the definition can't be used
    bool create(const char *xml);
    /// @return smallest size that everything fits in
    Size minimum_size();

    const Theme &theme() const { return look; }
    /// Map a parameter name to a number, or -1 if not found
    int param_by_name(const std::string &name) const;
    /// Make the widget receive changes of a given parameter
    void attach(int param, Widget *widget) { param_widgets.emplace(param, widget); }
    /// Change a parameter from the GUI
    void set_param_value(int param, float value);
    /// Update all the controls bound to a parameter
    void refresh(int param);
    /// Update everything
    void refresh();
    void on_idle();
    void queue_layout() { layout_pending = true; }
    void show_entry(int param, juce::Point<int> position);
    void show_scale_menu();
    /// Drop all the images prepared for the previous scale
    void scale_changed();

    void send_configure(const char *key, const char *value) override;
    void send_status(const char *key, const char *value) override;

    void paint(juce::Graphics &g) override;
    void resized() override;
    /// Receives clicks on the widgets, too
    void mouseDown(const juce::MouseEvent &e) override;
};

/// Create a widget of a type corresponding to the XML element, or return null
std::unique_ptr<Widget> create_container(const juce::String &element);
std::unique_ptr<Widget> create_control(const juce::String &element);
std::unique_ptr<Widget> create_graph(const juce::String &element);

};

#endif
