/* Calf DSP Library
 * JUCE user interface - LV2 plugin UI (X11)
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
#include <calf/lv2_atom.h>
#include <calf/lv2_atom_util.h>
#include <calf/lv2_data_access.h>
#include <calf/lv2_options.h>
#include <calf/lv2_ui.h>
#include <calf/lv2_urid.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace juce {
namespace detail {
// Implemented in juce_events. It's the only way to use JUCE without giving it a thread or a main loop.
bool dispatchNextMessageOnSystemQueue(bool returnIfNoPendingMessages);
};
};

using namespace calf_plugins;
using namespace calf_juce;

/// Must be the same as in lv2wrap.h
struct LV2_Calf_Descriptor {
    plugin_ctl_iface *(*get_pci)(LV2_Handle Instance);
};

#ifndef LV2_UI__scaleFactor
#define LV2_UI__scaleFactor LV2_UI_PREFIX "scaleFactor"
#endif

////////////////////////////////////////////////////////////////////////////////////////////////////

/// Window that shows the GUI enlarged or reduced
struct ScaledWindow: public juce::Component
{
    Gui &gui;
    float scale = 1.f;
    ScaledWindow(Gui &_gui)
    : gui(_gui)
    {
        setOpaque(true);
        addAndMakeVisible(gui);
    }
    /// Make the window fit a GUI of a given size
    void fit(int width, int height) { setSize((int)std::ceil(width * scale - 0.01f), (int)std::ceil(height * scale - 0.01f)); }
    void resized() override
    {
        gui.setTransform(juce::AffineTransform::scale(scale));
        gui.setBounds(0, 0, (int)std::ceil(getWidth() / scale - 0.01f), (int)std::ceil(getHeight() / scale - 0.01f));
    }
};

/// Represents the plugin in the GUI, using functions of the LV2 host. If the plugin runs in the same process,
/// graphs and lists are obtained directly from the plugin instance.
struct lv2_juce_ui: public plugin_ctl_iface
{
    /// This needs to be the first to be created, and the last to be destroyed
    juce::SharedResourcePointer<juce::ScopedJuceInitialiser_GUI> juce_init;

    const plugin_metadata_iface *metadata;
    LV2UI_Write_Function write_function;
    LV2UI_Controller controller;
    const LV2_URID_Map *urid_map = nullptr;
    const LV2UI_Resize *resize = nullptr;
    LV2UI_Widget parent = nullptr;
    plugin_ctl_iface *instance = nullptr;

    uint32_t string_type = 0, property_type = 0, event_transfer = 0;
    /// Variables that can be sent to the plugin as events
    std::map<std::string, uint32_t> variables;

    int param_count, param_offset;
    std::vector<float> params;
    /// Parameter that is currently being set by the host, and must not be sent back
    int receiving = -1;

    std::unique_ptr<Gui> gui;
    std::unique_ptr<ScaledWindow> window;
    /// All the open GUIs, as the scale is common to them
    static std::vector<lv2_juce_ui *> instances;
    float host_scale = 0.f;
    uint32_t last_idle = 0;
    bool resizing = false;

    lv2_juce_ui(const plugin_metadata_iface *md, LV2UI_Write_Function wf, LV2UI_Controller c, const LV2_Feature *const *features);
    ~lv2_juce_ui();
    bool create();
    void read_options(const LV2_Options_Option *options);
    void update_scale();
    int idle();
    void port_event(uint32_t port, uint32_t size, uint32_t format, const void *buffer);
    int set_size(int width, int height);
    /// Difference between sizes used by JUCE and by the host
    double platform_scale() const { return window->getPeer() ? window->getPeer()->getPlatformScaleFactor() : 1.0; }
    void send_size();
    /// JUCE wants to know which thread is used for the GUI, and hosts are allowed to change it between calls
    static void enter() { juce::MessageManager::getInstance()->setCurrentThreadAsMessageThread(); }

    float get_param_value(int param_no) override { return param_no >= 0 && param_no < param_count ? params[param_no] : 0.f; }
    void set_param_value(int param_no, float value) override;
    char *configure(const char *key, const char *value) override;
    void send_configures(send_configure_iface *sci) override;
    int send_status_updates(send_updates_iface *sui, int last_serial) override { return instance ? instance->send_status_updates(sui, last_serial) : 0; }
    const plugin_metadata_iface *get_metadata_iface() const override { return metadata; }
    const line_graph_iface *get_line_graph_iface() const override { return instance ? instance->get_line_graph_iface() : nullptr; }
    const phase_graph_iface *get_phase_graph_iface() const override { return instance ? instance->get_phase_graph_iface() : nullptr; }
    bool activate_preset(int, int) override { return false; }
    float get_level(unsigned int) override { return 0.f; }
    void execute(int) override {}
};

std::vector<lv2_juce_ui *> lv2_juce_ui::instances;

lv2_juce_ui::lv2_juce_ui(const plugin_metadata_iface *md, LV2UI_Write_Function wf, LV2UI_Controller c, const LV2_Feature *const *features)
: metadata(md)
, write_function(wf)
, controller(c)
, param_count(md->get_param_count())
, param_offset(md->get_param_port_offset())
{
    enter();
    for (int i = 0; i < param_count; i++)
        params.push_back(md->get_param_props(i)->def_value);

    LV2_Handle handle = nullptr;
    const LV2_Options_Option *options = nullptr;
    const LV2_Extension_Data_Feature *data_access = nullptr;
    for (int i = 0; features && features[i]; i++)
    {
        const char *uri = features[i]->URI;
        void *data = features[i]->data;
        if (!strcmp(uri, "http://lv2plug.in/ns/ext/instance-access"))
            handle = data;
        else if (!strcmp(uri, "http://lv2plug.in/ns/ext/data-access"))
            data_access = (const LV2_Extension_Data_Feature *)data;
        else if (!strcmp(uri, LV2_URID_MAP_URI))
            urid_map = (const LV2_URID_Map *)data;
        else if (!strcmp(uri, LV2_UI__parent))
            parent = data;
        else if (!strcmp(uri, LV2_UI__resize))
            resize = (const LV2UI_Resize *)data;
        else if (!strcmp(uri, LV2_OPTIONS__options))
            options = (const LV2_Options_Option *)data;
    }
    if (urid_map && options)
        read_options(options);
    if (handle && data_access && data_access->data_access)
    {
        const LV2_Calf_Descriptor *calf = (const LV2_Calf_Descriptor *)data_access->data_access("http://foltman.com/ns/calf-plugin-instance");
        if (calf && calf->get_pci)
            instance = calf->get_pci(handle);
    }
    // the event input port exists only in some of the plugins
    if (urid_map && (md->get_midi() || md->sends_live_updates()))
    {
        auto map = [this](const char *uri) { return urid_map->map(urid_map->handle, uri); };
        string_type = map(LV2_ATOM__String);
        property_type = map(LV2_ATOM__Property);
        event_transfer = map(LV2_ATOM__eventTransfer);
        std::vector<std::string> names;
        md->get_configure_vars(names);
        for (const std::string &name : names)
            variables[name] = map(("urn:calf:" + name).c_str());
    }
    instances.push_back(this);
}

lv2_juce_ui::~lv2_juce_ui()
{
    instances.erase(std::remove(instances.begin(), instances.end(), this), instances.end());
    window.reset();
}

void lv2_juce_ui::read_options(const LV2_Options_Option *options)
{
    const uint32_t scale_key = urid_map->map(urid_map->handle, LV2_UI__scaleFactor);
    const uint32_t float_type = urid_map->map(urid_map->handle, LV2_ATOM__Float);
    for (; options->key; options++)
    {
        if (options->key != scale_key || options->type != float_type || options->size != sizeof(float) || !options->value)
            continue;
        const float value = *(const float *)options->value;
        if (value > 0.f)
            host_scale = juce::jlimit(0.5f, 4.f, value);
    }
}

bool lv2_juce_ui::create()
{
    std::set<std::string> conditions = { "lv2gui" };
    if (instance)
        conditions.insert("directlink");
    if (instance || event_transfer)
        conditions.insert("configure");
    gui.reset(new Gui(this, conditions));
    char *xml = metadata->get_gui_xml("gui");
    const bool ok = xml && gui->create(xml);
    free(xml);
    if (!ok)
    {
        fprintf(stderr, "Calf: can't create GUI for '%s', check if files in " PKGLIBDIR " are installed correctly\n", metadata->get_id());
        return false;
    }

    window.reset(new ScaledWindow(*gui));
    window->addToDesktop(juce::DesktopWindowOptions{}.withStyleFlags(0).withParentX11Window((uint64_t)(uintptr_t)parent));
    gui->host_scale = juce::roundToInt(100 * (host_scale > 0.f ? host_scale : platform_scale()));
    update_scale();
    window->setVisible(true);
    gui->on_size_change = [this] {
        window->fit(gui->getWidth(), gui->getHeight());
        send_size();
    };
    gui->on_scale_choice = [](int percent) {
        Config::save_scale(percent);
        for (lv2_juce_ui *ui : instances)
        {
            if (!ui->window)
                continue;
            ui->gui->chosen_scale = percent;
            ui->update_scale();
        }
    };
    send_configures(gui.get());
    return true;
}

void lv2_juce_ui::update_scale()
{
    const int percent = gui->chosen_scale ? gui->chosen_scale : gui->host_scale;
    window->scale = percent / 100.f / platform_scale();
    const Size size = gui->minimum_size();
    window->fit(size.w, size.h);
    // in case the size is the same
    window->resized();
    gui->scale_changed();
    send_size();
}

void lv2_juce_ui::send_size()
{
    if (resize && !resizing)
        resize->ui_resize(resize->handle, juce::roundToInt(window->getWidth() * platform_scale()), juce::roundToInt(window->getHeight() * platform_scale()));
}

int lv2_juce_ui::set_size(int width, int height)
{
    enter();
    const juce::ScopedValueSetter<bool> guard(resizing, true);
    window->setSize(juce::roundToInt(width / platform_scale()), juce::roundToInt(height / platform_scale()));
    return 0;
}

int lv2_juce_ui::idle()
{
    enter();
    while (juce::detail::dispatchNextMessageOnSystemQueue(true))
        ;
    // hosts may call it more often than it's useful to update the graphs
    const uint32_t now = juce::Time::getMillisecondCounter();
    if (now - last_idle >= 30)
    {
        last_idle = now;
        gui->on_idle();
    }
    return 0;
}

void lv2_juce_ui::set_param_value(int param_no, float value)
{
    if (param_no < 0 || param_no >= param_count)
        return;
    params[param_no] = value;
    if (receiving != param_no)
        write_function(controller, param_no + param_offset, sizeof(float), 0, &params[param_no]);
}

void lv2_juce_ui::port_event(uint32_t port, uint32_t size, uint32_t format, const void *buffer)
{
    enter();
    const int param = (int)port - param_offset;
    if (param >= 0 && param < param_count)
    {
        if (format != 0 || size != sizeof(float))
            return;
        const float value = *(const float *)buffer;
        if (std::fabs(params[param] - value) < 0.00001)
            return;
        const juce::ScopedValueSetter<int> guard(receiving, param);
        gui->set_param_value(param, value);
        return;
    }
    if (!event_transfer || format != event_transfer || size < sizeof(LV2_Atom_Property))
        return;
    // configure variables sent by the plugin
    const LV2_Atom_Property *prop = (const LV2_Atom_Property *)buffer;
    if (prop->atom.type != property_type || prop->body.value.type != string_type || prop->body.value.size > size - sizeof(LV2_Atom_Property))
        return;
    const std::string value((const char *)(prop + 1), strnlen((const char *)(prop + 1), prop->body.value.size));
    for (const auto &v : variables)
        if (v.second == prop->body.key)
            gui->send_configure(v.first.c_str(), value.c_str());
}

char *lv2_juce_ui::configure(const char *key, const char *value)
{
    auto i = variables.find(key);
    if (event_transfer && i != variables.end())
    {
        // let the plugin set the variable in its own thread
        const uint32_t length = strlen(value) + 1;
        std::vector<uint64_t> buffer((sizeof(LV2_Atom_Property) + length + 7) / 8);
        LV2_Atom_Property *prop = (LV2_Atom_Property *)buffer.data();
        prop->atom.type = property_type;
        prop->atom.size = sizeof(LV2_Atom_Property_Body) + length;
        prop->body.key = i->second;
        prop->body.context = 0;
        prop->body.value.type = string_type;
        prop->body.value.size = length;
        memcpy(prop + 1, value, length);
        write_function(controller, param_count + param_offset, sizeof(LV2_Atom_Property) + length, event_transfer, prop);
        return nullptr;
    }
    if (instance)
        return instance->configure(key, value);
    return strdup("Configuration not available because of lack of instance-access/data-access");
}

void lv2_juce_ui::send_configures(send_configure_iface *sci)
{
    if (instance)
        instance->send_configures(sci);
    else if (event_transfer)
    {
        // ask the plugin to send all the variables as events
        struct { LV2_Atom_String str; char text[8]; } request = { { { 2, string_type } }, "?" };
        write_function(controller, param_count + param_offset, sizeof(LV2_Atom_String) + 2, event_transfer, &request);
    }
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static LV2UI_Handle ui_instantiate(const LV2UI_Descriptor *, const char *plugin_uri, const char *, LV2UI_Write_Function write_function,
    LV2UI_Controller controller, LV2UI_Widget *widget, const LV2_Feature *const *features)
{
    const plugin_metadata_iface *md = plugin_registry::instance().get_by_uri(plugin_uri);
    if (!md)
        return nullptr;
    std::unique_ptr<lv2_juce_ui> ui(new lv2_juce_ui(md, write_function, controller, features));
    if (!ui->create())
        return nullptr;
    *widget = (LV2UI_Widget)ui->window->getWindowHandle();
    return ui.release();
}

static void ui_cleanup(LV2UI_Handle handle)
{
    lv2_juce_ui::enter();
    delete (lv2_juce_ui *)handle;
}

static void ui_port_event(LV2UI_Handle handle, uint32_t port, uint32_t size, uint32_t format, const void *buffer)
{
    ((lv2_juce_ui *)handle)->port_event(port, size, format, buffer);
}

static int ui_idle(LV2UI_Handle handle)
{
    return ((lv2_juce_ui *)handle)->idle();
}

static int ui_resize(LV2UI_Feature_Handle handle, int width, int height)
{
    return ((lv2_juce_ui *)handle)->set_size(width, height);
}

static const void *ui_extension_data(const char *uri)
{
    static const LV2UI_Idle_Interface idle = { ui_idle };
    static const LV2UI_Resize resize = { nullptr, ui_resize };
    if (!strcmp(uri, LV2_UI__idleInterface))
        return &idle;
    if (!strcmp(uri, LV2_UI__resize))
        return &resize;
    return nullptr;
}

extern "C" __attribute__((visibility("default"))) const LV2UI_Descriptor *lv2ui_descriptor(uint32_t index)
{
    static const LV2UI_Descriptor descriptors[] = {
        { "http://calf.sourceforge.net/plugins/gui/juce-gui", ui_instantiate, ui_cleanup, ui_port_event, ui_extension_data },
        // for plugins that can't be used without access to the instance
        { "http://calf.sourceforge.net/plugins/gui/juce-gui-req", ui_instantiate, ui_cleanup, ui_port_event, ui_extension_data },
    };
    return index < 2 ? &descriptors[index] : nullptr;
}
