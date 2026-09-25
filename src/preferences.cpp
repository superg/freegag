#include "preferences.h"
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include "portable_string.h"



namespace freegag
{

constexpr std::string_view game_preferences_section = "Game";
constexpr std::string_view window_preferences_section = "Window";

using PreferenceKey = std::pair<std::string, std::string>;
using Preferences = std::map<PreferenceKey, std::string>;

std::string trim_preference_text(std::string value)
{
    const size_t first = value.find_first_not_of(" \t\n");
    if(first == std::string::npos)
        return {};
    const size_t last = value.find_last_not_of(" \t\n");

    return value.substr(first, last - first + 1);
}


Preferences parse_preferences(const std::filesystem::path &path)
{
    Preferences preferences;
    std::ifstream stream(path);
    std::string section;
    std::string line;
    while(std::getline(stream, line))
    {
        line = trim_preference_text(std::move(line));
        if(line.empty() || line.front() == ';' || line.front() == '#')
            continue;
        if(line.front() == '[' && line.back() == ']')
        {
            section = trim_preference_text(line.substr(1, line.size() - 2));
            continue;
        }
        const size_t separator = line.find('=');
        if(separator != std::string::npos && !section.empty())
            preferences[{ section, trim_preference_text(line.substr(0, separator)) }] = trim_preference_text(line.substr(separator + 1));
    }

    return preferences;
}


bool read_preference_bool(const Preferences &preferences, std::string_view key, bool default_value = false)
{
    const auto found = preferences.find({ std::string(game_preferences_section), std::string(key) });
    if(found == preferences.end())
        return default_value;
    if(compare_ascii_case_insensitive(found->second, "true") == 0)
        return true;
    if(compare_ascii_case_insensitive(found->second, "false") == 0)
        return false;

    return default_value;
}


bool read_preference_number(const Preferences &preferences, std::string_view section, std::string_view key, int64_t minimum, int64_t maximum, int64_t *result)
{
    const auto found = preferences.find({ std::string(section), std::string(key) });
    if(found == preferences.end() || found->second.empty())
        return false;

    errno = 0;
    char *end = nullptr;
    const char *value = found->second.c_str();
    const long long parsed = std::strtoll(value, &end, 0);
    while(end != nullptr && std::isspace((unsigned char)*end))
        ++end;
    if(errno == ERANGE || end == value || end == nullptr || *end != '\0' || parsed < minimum || parsed > maximum)
        return false;
    *result = parsed;

    return true;
}


ApplicationPreferences load_application_preferences(const std::filesystem::path &path)
{
    ApplicationPreferences preferences;
    if(!std::filesystem::is_regular_file(path))
        return preferences;

    const Preferences parsed = parse_preferences(path);
    preferences.fullscreen = read_preference_bool(parsed, "Fullscreen");
    preferences.integer_scaling = read_preference_bool(parsed, "IntegerScaling", true);
    preferences.low_color_resources = read_preference_bool(parsed, "LowColorResources");
    preferences.sound = read_preference_bool(parsed, "Sound", true);
    preferences.subtitles = read_preference_bool(parsed, "Subtitles");

    int64_t left;
    int64_t top;
    int64_t right;
    int64_t bottom;
    if(read_preference_number(parsed, window_preferences_section, "Left", INT32_MIN, INT32_MAX, &left) && read_preference_number(parsed, window_preferences_section, "Top", INT32_MIN, INT32_MAX, &top)
        && read_preference_number(parsed, window_preferences_section, "Right", INT32_MIN, INT32_MAX, &right)
        && read_preference_number(parsed, window_preferences_section, "Bottom", INT32_MIN, INT32_MAX, &bottom))
    {
        preferences.window_rectangle = PortableRectangle{ (int32_t)left, (int32_t)top, (int32_t)right, (int32_t)bottom };
    }

    return preferences;
}


void write_application_preferences(const std::filesystem::path &path, const ApplicationPreferences &preferences)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if(!stream)
        return;
    stream << "[Game]\n";
    stream << "Fullscreen=" << (preferences.fullscreen ? "true" : "false") << '\n';
    stream << "IntegerScaling=" << (preferences.integer_scaling ? "true" : "false") << '\n';
    stream << "LowColorResources=" << (preferences.low_color_resources ? "true" : "false") << '\n';
    stream << "Sound=" << (preferences.sound ? "true" : "false") << '\n';
    stream << "Subtitles=" << (preferences.subtitles ? "true" : "false") << '\n';
    if(preferences.window_rectangle.has_value())
    {
        const PortableRectangle &rectangle = *preferences.window_rectangle;
        stream << "\n[Window]\n";
        stream << "Bottom=" << rectangle.bottom << '\n';
        stream << "Left=" << rectangle.left << '\n';
        stream << "Right=" << rectangle.right << '\n';
        stream << "Top=" << rectangle.top << '\n';
    }
}

}
