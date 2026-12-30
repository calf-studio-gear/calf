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

#include "style.h"
#include <fontconfig/fontconfig.h>

using namespace juce;

namespace calf_juce {

////////////////////////////////////////////////////////////////////////////////////////////////////

static const char *state_names[STATE_COUNT] = { "NORMAL", "ACTIVE", "PRELIGHT", "SELECTED", "INSENSITIVE" };

Colour Style::colour(const char *type, State state) const
{
    auto i = colours.find(type + std::to_string((int)state));
    if (i == colours.end())
        i = colours.find(type + std::to_string((int)NORMAL));
    if (i != colours.end())
        return i->second;
    // what GTK+ would use without any theme
    if (!strcmp(type, "bg"))
        return Colour(0xffdcdad5);
    if (!strcmp(type, "base"))
        return Colours::white;
    return Colours::black;
}

float Style::prop(const char *name, float def) const
{
    auto i = props.find(name);
    return i == props.end() ? def : String(i->second).getFloatValue();
}

Font Style::font() const
{
    return sans_font(font_points * 96.f / 72.f);
}

static String find_sans()
{
    // JUCE has its own list of preferred sans serif fonts, which ignores the system configuration
    String family = Font::getDefaultSansSerifFontName();
    if (FcPattern *pattern = FcNameParse((const FcChar8 *)"Sans"))
    {
        FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
        FcDefaultSubstitute(pattern);
        FcResult result;
        if (FcPattern *match = FcFontMatch(nullptr, pattern, &result))
        {
            FcChar8 *name = nullptr;
            if (FcPatternGetString(match, FC_FAMILY, 0, &name) == FcResultMatch)
                family = String::fromUTF8((const char *)name);
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pattern);
    }
    return family;
}

Font sans_font(float pixels, bool bold)
{
    static const String family = find_sans();
    return Font(FontOptions(family, 12.f, bold ? Font::bold : Font::plain).withPointHeight(pixels));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static File config_file()
{
    const File file(File::getSpecialLocation(File::userHomeDirectory).getChildFile(".calfrc"));
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (!file.existsAsFile() && xdg && File::isAbsolutePath(String::fromUTF8(xdg)))
        return File(String::fromUTF8(xdg)).getChildFile("calf/calfrc");
    return file;
}

Config Config::load()
{
    Config cfg;
    const File file = config_file();
    StringArray lines;
    if (file.existsAsFile())
        file.readLines(lines);
    String section;
    for (const auto &l : lines)
    {
        String line = l.trim();
        if (line.startsWithChar('['))
            section = line.substring(1).upToFirstOccurrenceOf("]", false, false);
        if (section != "gui" || line.startsWithChar('#') || !line.containsChar('='))
            continue;
        String key = line.upToFirstOccurrenceOf("=", false, false).trim();
        String value = line.fromFirstOccurrenceOf("=", false, false).trim();
        if (key == "style" && value.isNotEmpty())
            cfg.style = value.toStdString();
        if (key == "show-rack-ears")
            cfg.rack_ears = value == "true" || value.getIntValue() != 0;
        if (key == "scale" && value.getIntValue() > 0)
            cfg.scale = jlimit(50, 400, value.getIntValue());
    }
    return cfg;
}

void Config::save_scale(int percent)
{
    const File file = config_file();
    StringArray lines;
    if (file.existsAsFile())
        file.readLines(lines);
    while (lines.size() && lines[lines.size() - 1].trim().isEmpty())
        lines.remove(lines.size() - 1);

    int section = -1;
    for (int i = 0; i < lines.size(); i++)
    {
        const String line = lines[i].trim();
        if (line.startsWithChar('['))
        {
            if (section != -1)
                break;
            if (line == "[gui]")
                section = i;
        }
        else if (section != -1 && line.upToFirstOccurrenceOf("=", false, false).trim() == "scale")
            lines.remove(i--);
    }
    if (section == -1)
    {
        section = lines.size();
        lines.add("[gui]");
    }
    lines.insert(section + 1, "scale=" + String(percent));
    file.getParentDirectory().createDirectory();
    if (!file.replaceWithText(lines.joinIntoString("\n") + "\n", false, false, "\n"))
        fprintf(stderr, "Calf: can't write to %s\n", file.getFullPathName().toRawUTF8());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

Theme::Theme(const File &directory)
: dir(directory)
{
    parse(dir.getChildFile("gtk.rc").loadFileAsString());
}

static bool parse_colour(const String &value, Colour &colour)
{
    if (value.startsWithChar('{'))
    {
        StringArray rgb;
        rgb.addTokens(value.removeCharacters("{} \t"), ",", "");
        if (rgb.size() < 3)
            return false;
        float c[3];
        for (int i = 0; i < 3; i++)
            // integers are 16-bit components
            c[i] = rgb[i].containsChar('.') || rgb[i].getIntValue() <= 1 ? rgb[i].getFloatValue() : rgb[i].getFloatValue() / 65535.f;
        colour = Colour::fromFloatRGBA(c[0], c[1], c[2], 1.f);
        return true;
    }
    String v = value.unquoted();
    if (v.startsWithChar('#'))
    {
        v = v.substring(1);
        const int digits = v.length() / 3;
        if (digits < 1)
            return false;
        uint8 c[3];
        for (int i = 0; i < 3; i++)
        {
            String part = v.substring(i * digits, (i + 1) * digits);
            c[i] = (uint8)(digits == 1 ? part.getHexValue32() * 17 : part.substring(0, 2).getHexValue32());
        }
        colour = Colour(c[0], c[1], c[2]);
        return true;
    }
    colour = Colours::findColourForName(v, Colours::black);
    return true;
}

static String strip_comment(const String &line)
{
    bool quoted = false;
    for (int i = 0; i < line.length(); i++)
    {
        if (line[i] == '"')
            quoted = !quoted;
        else if (line[i] == '#' && !quoted)
            return line.substring(0, i);
    }
    return line;
}

/// Only 'style' blocks are needed, as Calf themes all assign them to widgets in the same way
void Theme::parse(const String &text)
{
    StringArray lines;
    lines.addLines(text);
    Style *current = nullptr;
    for (const auto &l : lines)
    {
        String line = strip_comment(l).trim();
        if (line.startsWith("style"))
        {
            StringArray tokens;
            tokens.addTokens(line, " \t={", "\"");
            tokens.removeEmptyStrings();
            if (tokens.size() < 2)
                continue;
            Style &style = styles[tokens[1].unquoted().toStdString()];
            if (tokens.size() > 2 && tokens[2].isQuotedString())
                style = this->style(tokens[2].unquoted().toStdString());
            else if (tokens[1].unquoted() != "calf-default")
                style = this->style("calf-default");
            current = &style;
            continue;
        }
        if (line.startsWithChar('}'))
            current = nullptr;
        if (!current || !line.containsChar('='))
            continue;

        String key = line.upToFirstOccurrenceOf("=", false, false).removeCharacters(" \t");
        String value = line.fromFirstOccurrenceOf("=", false, false).trim();
        if (key.contains("::"))
            current->props[key.toStdString()] = value.toStdString();
        else if (key == "xthickness")
            current->xthickness = value.getIntValue();
        else if (key == "ythickness")
            current->ythickness = value.getIntValue();
        else if (key == "font_name")
            current->font_points = value.unquoted().fromLastOccurrenceOf(" ", false, false).getFloatValue();
        else if (key == "bg_pixmap[NORMAL]")
            current->bg_pixmap = File::createFileWithoutCheckingPath("/" + value.unquoted()).getFileNameWithoutExtension();
        else
        {
            Colour colour;
            String type = key.upToFirstOccurrenceOf("[", false, false);
            String state = key.fromFirstOccurrenceOf("[", false, false).upToFirstOccurrenceOf("]", false, false);
            for (int i = 0; i < STATE_COUNT; i++)
                if (state == state_names[i] && parse_colour(value, colour))
                    current->colours[type.toStdString() + std::to_string(i)] = colour;
        }
    }
}

const Style &Theme::style(const std::string &name) const
{
    static const Style none;
    auto i = styles.find(name);
    return i == styles.end() ? none : i->second;
}

Image Theme::image(const String &name) const
{
    auto i = images.find(name);
    if (i != images.end())
        return i->second;
    File file = dir.getChildFile(name + ".png");
    // the software renderer expects software images
    Image image = file.existsAsFile() ? SoftwareImageType().convert(ImageFileFormat::loadFrom(file)) : Image();
    return images[name] = image;
}

};
