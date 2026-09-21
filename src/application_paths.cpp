#include "application_paths.h"
#include <system_error>
#include "portable_path.h"



namespace freegag
{

static bool find_application_archive(const std::filesystem::path &directory, const char *name, std::filesystem::path *archive)
{
    std::filesystem::path resolved;
    std::error_code error;
    if(directory.empty() || !resolve_existing_host_path_case_insensitive(directory / name, &resolved) || !std::filesystem::is_regular_file(resolved, error))
        return false;
    *archive = std::move(resolved);
    return true;
}


static bool select_application_file_root(const std::filesystem::path &directory, ApplicationFileRootSelection *selection)
{
    std::filesystem::path archive;
    bool gary = find_application_archive(directory, "GARY.CDF", &archive);
    if(!gary && !find_application_archive(directory, "Gag01.cdf", &archive))
        return false;

    std::error_code error;
    std::filesystem::path absolute_directory = std::filesystem::absolute(directory, error);
    if(error)
        return false;
    selection->directory = absolute_directory.lexically_normal();
    selection->archive = std::filesystem::absolute(archive, error).lexically_normal();
    if(error)
        return false;
    selection->gary = gary;
    return true;
}


static bool select_requested_application_file_root(const std::filesystem::path &working_directory, const std::filesystem::path &requested_archive, ApplicationFileRootSelection *selection)
{
    std::filesystem::path requested_path = normalize_host_path(requested_archive);
    if(requested_path.is_relative())
        requested_path = (working_directory.empty() ? std::filesystem::path(".") : working_directory) / requested_path;

    std::filesystem::path resolved_archive;
    std::error_code error;
    if(!resolve_existing_host_path_case_insensitive(requested_path, &resolved_archive) || !std::filesystem::is_regular_file(resolved_archive, error))
        return false;
    const std::string extension = resolved_archive.extension().string();
    if(compare_ascii_case_insensitive(extension.c_str(), ".cdf") != 0)
        return false;

    selection->archive = std::filesystem::absolute(resolved_archive, error).lexically_normal();
    if(error)
        return false;
    selection->directory = selection->archive.parent_path();
    const std::string file_name = selection->archive.filename().string();
    selection->gary = compare_ascii_case_insensitive(file_name.c_str(), "GARY.CDF") == 0;
    return true;
}


bool select_application_file_root(const std::filesystem::path &executable_directory, const std::filesystem::path &working_directory, const std::filesystem::path &requested_archive,
    ApplicationFileRootSelection *selection)
{
    if(selection == nullptr)
        return false;
    *selection = {};
    if(!requested_archive.empty())
        return select_requested_application_file_root(working_directory, requested_archive, selection);
    return select_application_file_root(executable_directory, selection) || select_application_file_root(working_directory, selection);
}

}
