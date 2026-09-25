#include "host_file.h"
#include <string>
#include "portable_string.h"



namespace freegag
{

std::optional<std::filesystem::path> resolve_host_regular_file(const std::filesystem::path &requested_path)
{
    std::error_code error;
    if(std::filesystem::is_regular_file(requested_path, error))
        return requested_path;

    error.clear();
    std::filesystem::path directory = requested_path.parent_path();
    if(directory.empty())
        directory = ".";
    const std::string requested_name = requested_path.filename().generic_string();
    std::optional<std::filesystem::path> resolved_path;
    for(std::filesystem::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error))
    {
        if(!entry->is_regular_file(error))
        {
            if(error)
                return std::nullopt;
            continue;
        }
        const std::string candidate_name = entry->path().filename().generic_string();
        if(!strings_equal_case_insensitive(candidate_name, requested_name))
            continue;
        if(!resolved_path.has_value() || candidate_name < resolved_path->filename().generic_string())
            resolved_path = entry->path();
    }
    if(error)
        return std::nullopt;

    return resolved_path;
}


bool host_file_exists(const std::filesystem::path &directory, std::string_view file_name)
{
    return resolve_host_regular_file(directory / file_name).has_value();
}

}
