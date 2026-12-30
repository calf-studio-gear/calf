/* Calf DSP Library
 * JUCE user interface - themes: gtk.rc parser and image loading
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

#ifndef CALF_JUCE_STYLE_H
#define CALF_JUCE_STYLE_H

#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include <string>

namespace calf_juce {

enum State { NORMAL, ACTIVE, PRELIGHT, SELECTED, INSENSITIVE, STATE_COUNT };

/// One 'style "name" { }' block of a theme, with its parent already merged in
struct Style
{
    int xthickness = 0, ythickness = 0;
    float font_points = 8.f;
    juce::String bg_pixmap;
    /// Keys are "fg", "bg", "base" or "text", with the state number appended
    std::map<std::string, juce::Colour> colours;
    /// "CalfKnob::ring-width" style properties, kept as text
    std::map<std::string, std::string> props;

    juce::Colour colour(const char *type, State state = NORMAL) const;
    float prop(const char *name, float def) const;
    /// Font sizes in themes are points, assuming 96 dpi. Scaling is up to JUCE.
    juce::Font font() const;
};

/// Settings shared with calfjackhost (~/.calfrc)
struct Config
{
    std::string style = "Calf_Default";
    bool rack_ears = true;
    /// Size of the GUI in percent, or 0 to let the host decide
    int scale = 0;
    static Config load();
    /// Store only the scale, leaving everything else in the file intact
    static void save_scale(int percent);
};

/// A directory with gtk.rc and a set of PNG files
class Theme
{
    juce::File dir;
    std::map<std::string, Style> styles;
    mutable std::map<juce::String, juce::Image> images;
    void parse(const juce::String &text);
public:
    explicit Theme(const juce::File &directory);
    const Style &style(const std::string &name) const;
    /// @return image by file name without extension, or null image if the theme doesn't have it
    juce::Image image(const juce::String &name) const;
};

/// The font fontconfig uses for "Sans", at a given em size in pixels
juce::Font sans_font(float pixels, bool bold = false);

};

#endif
