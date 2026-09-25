#pragma once

#include <filesystem>
#include <optional>
#include <string_view>



namespace freegag
{

std::optional<std::filesystem::path> resolve_host_regular_file(const std::filesystem::path &requested_path);
bool host_file_exists(const std::filesystem::path &directory, std::string_view file_name);

}
