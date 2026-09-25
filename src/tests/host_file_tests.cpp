#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include "host_file.h"



namespace freegag
{

struct HostFileTemporaryDirectory
{
    HostFileTemporaryDirectory()
        : path(std::filesystem::temp_directory_path() / ("freegag-host-file-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        std::filesystem::create_directory(path);
    }

    ~HostFileTemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path path;
};

void require_host_file(bool condition, const char *message)
{
    if(!condition)
        throw std::runtime_error(message);
}


void create_host_file(const std::filesystem::path &path)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << path.filename().generic_string();
}


void test_exact_and_case_insensitive_resolution()
{
    const HostFileTemporaryDirectory directory;
    const std::filesystem::path exact_path = directory.path / "START.CFG";
    create_host_file(exact_path);

    const std::optional<std::filesystem::path> exact = resolve_host_regular_file(exact_path);
    require_host_file(exact.has_value() && *exact == exact_path, "exact host filename was not preferred");

    const std::optional<std::filesystem::path> folded = resolve_host_regular_file(directory.path / "Start.cfg");
    require_host_file(folded.has_value() && folded->filename() == "START.CFG", "case-insensitive host filename was not resolved");
    require_host_file(host_file_exists(directory.path, "start.cfg"), "case-insensitive host existence check failed");
}


void test_mixed_case_resource_name()
{
    const HostFileTemporaryDirectory directory;
    create_host_file(directory.path / "MZRET00r.RWV");
    const std::optional<std::filesystem::path> resolved = resolve_host_regular_file(directory.path / "mzret00r.rwv");
    require_host_file(resolved.has_value() && resolved->filename() == "MZRET00r.RWV", "mixed-case resource filename was not resolved");
}


void test_deterministic_case_only_collision()
{
    const HostFileTemporaryDirectory directory;
    create_host_file(directory.path / "Case.Dat");
    create_host_file(directory.path / "case.dat");

    size_t matching_files = 0;
    for(const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(directory.path))
        if(entry.is_regular_file())
            ++matching_files;
    if(matching_files != 2)
        return;

    const std::optional<std::filesystem::path> resolved = resolve_host_regular_file(directory.path / "CASE.DAT");
    require_host_file(resolved.has_value() && resolved->filename() == "Case.Dat", "case-only collision was not resolved deterministically");
}


void test_missing_path()
{
    const HostFileTemporaryDirectory directory;
    require_host_file(!resolve_host_regular_file(directory.path / "missing" / "FILE.DAT").has_value(), "missing directory produced a host-file match");
    require_host_file(!host_file_exists(directory.path, "FILE.DAT"), "missing host file was reported as present");
}

}


int main()
{
    try
    {
        freegag::test_exact_and_case_insensitive_resolution();
        freegag::test_mixed_case_resource_name();
        freegag::test_deterministic_case_only_collision();
        freegag::test_missing_path();
    }
    catch(const std::exception &exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }

    return 0;
}
