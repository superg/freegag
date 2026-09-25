#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include "preferences.h"



namespace freegag
{

struct TemporaryDirectory
{
    TemporaryDirectory()
        : path(std::filesystem::temp_directory_path() / ("freegag-preferences-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        std::filesystem::create_directory(path);
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path path;
};

void require(bool condition, const char *message)
{
    if(!condition)
        throw std::runtime_error(message);
}


void write_text(const std::filesystem::path &path, const std::string &text)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << text;
}


std::string read_text(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);

    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}


void test_missing_file()
{
    const TemporaryDirectory directory;
    const std::filesystem::path path = directory.path / "freegag.ini";
    const ApplicationPreferences preferences = load_application_preferences(path);

    require(!std::filesystem::exists(path), "loading defaults created a missing preference file");
    require(!preferences.fullscreen, "fullscreen default is incorrect");
    require(preferences.integer_scaling, "integer-scaling default is incorrect");
    require(!preferences.low_color_resources, "low-color default is incorrect");
    require(preferences.sound, "sound default is incorrect");
    require(!preferences.subtitles, "subtitle default is incorrect");
    require(!preferences.window_rectangle.has_value(), "window rectangle default is incorrect");
}


void test_valid_and_malformed_values()
{
    const TemporaryDirectory directory;
    const std::filesystem::path path = directory.path / "freegag.ini";
    write_text(path, R"ini([Game]
Fullscreen=TrUe
IntegerScaling=invalid
LowColorResources=true
Sound=FALSE
Subtitles=true
Unknown=true

[Window]
Left=-20
Top=30
Right=700
Bottom=510
)ini");

    const ApplicationPreferences preferences = load_application_preferences(path);
    require(preferences.fullscreen, "fullscreen was not parsed");
    require(preferences.integer_scaling, "malformed integer scaling did not use its default");
    require(preferences.low_color_resources, "low-color resources were not parsed");
    require(!preferences.sound, "sound was not parsed");
    require(preferences.subtitles, "subtitles were not parsed");
    require(preferences.window_rectangle.has_value(), "window rectangle was not parsed");
    require(preferences.window_rectangle->left == -20 && preferences.window_rectangle->top == 30 && preferences.window_rectangle->right == 700 && preferences.window_rectangle->bottom == 510,
        "window rectangle values are incorrect");

    write_text(path, R"ini([Window]
Left=-2147483649
Top=0
Right=640
Bottom=480
)ini");
    const ApplicationPreferences partial = load_application_preferences(path);
    require(!partial.fullscreen && partial.integer_scaling && !partial.low_color_resources && partial.sound && !partial.subtitles, "missing game settings did not use defaults");
    require(!partial.window_rectangle.has_value(), "out-of-range geometry was accepted");
}


void test_canonical_round_trip()
{
    const TemporaryDirectory directory;
    const std::filesystem::path path = directory.path / "freegag.ini";
    ApplicationPreferences preferences;
    preferences.fullscreen = true;
    preferences.integer_scaling = false;
    preferences.low_color_resources = true;
    preferences.sound = false;
    preferences.subtitles = true;
    preferences.window_rectangle = PortableRectangle{ -10, 20, 790, 620 };
    write_text(path, "[Game]\nUnknown=true\n");
    write_application_preferences(path, preferences);

    const std::string expected = R"ini([Game]
Fullscreen=true
IntegerScaling=false
LowColorResources=true
Sound=false
Subtitles=true

[Window]
Bottom=620
Left=-10
Right=790
Top=20
)ini";
    require(read_text(path) == expected, "preference output is not canonical LF text");

    const ApplicationPreferences loaded = load_application_preferences(path);
    require(loaded.fullscreen && !loaded.integer_scaling && loaded.low_color_resources && !loaded.sound && loaded.subtitles, "round-trip game settings are incorrect");
    require(loaded.window_rectangle.has_value() && loaded.window_rectangle->left == -10 && loaded.window_rectangle->top == 20 && loaded.window_rectangle->right == 790
                && loaded.window_rectangle->bottom == 620,
        "round-trip window rectangle is incorrect");

    preferences.window_rectangle.reset();
    write_application_preferences(path, preferences);
    const std::string without_window = read_text(path);
    require(without_window.find("[Window]") == std::string::npos, "empty window geometry was serialized");
    require(without_window.find("Unknown") == std::string::npos, "unknown preference was preserved");
}

}


int main()
{
    try
    {
        freegag::test_missing_file();
        freegag::test_valid_and_malformed_values();
        freegag::test_canonical_round_trip();
    }
    catch(const std::exception &exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }

    return 0;
}
