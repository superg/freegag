#pragma once

#include <filesystem>
#include <optional>
#include "portable_types.h"



namespace freegag
{

struct ApplicationPreferences
{
    bool fullscreen{};
    bool integer_scaling{ true };
    bool low_color_resources{};
    bool sound{ true };
    bool subtitles{};
    std::optional<PortableRectangle> window_rectangle;
};

ApplicationPreferences load_application_preferences(const std::filesystem::path &path);
void write_application_preferences(const std::filesystem::path &path, const ApplicationPreferences &preferences);

}
