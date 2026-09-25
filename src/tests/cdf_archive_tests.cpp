#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include "cdf_archive.h"
#include "resource.h"



namespace freegag
{

struct CdfTemporaryDirectory
{
    CdfTemporaryDirectory()
        : path(std::filesystem::temp_directory_path() / ("freegag-cdf-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        std::filesystem::create_directory(path);
    }

    ~CdfTemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path path;
};

void require_cdf(bool condition, const char *message)
{
    if(!condition)
        throw std::runtime_error(message);
}


uint8_t classify_runtime_media_data(const void *data, size_t size)
{
    if(size >= 2 && ((const uint8_t *)data)[0] == 'B' && ((const uint8_t *)data)[1] == 'M')
        return 1;
    if(size >= 1 && ((const uint8_t *)data)[0] == 'W')
        return 2;

    return 0;
}


uint32_t get_async_file_size(AsyncFileRecord *)
{
    return 0;
}


uint32_t set_async_file_position(AsyncFileRecord *, uint32_t)
{
    return 0;
}


AsyncFileRecord *open_async_file_record(AsyncFileHost *, const char *, uint32_t, uint32_t, uint32_t)
{
    return nullptr;
}


AsyncFileRecord *open_async_file_record(AsyncFileHost *, std::shared_ptr<SharedBinaryFile>, uint32_t, uint32_t, uint32_t)
{
    return nullptr;
}


AsyncFileRecord *duplicate_async_file_record(AsyncFileRecord *, uint32_t, uint32_t, uint32_t)
{
    return nullptr;
}


uint32_t close_async_file_record(AsyncFileRecord *)
{
    return 0;
}


uint32_t read_async_file_record(AsyncFileRecord *, void *, uint32_t, uint32_t *, int32_t)
{
    return 0;
}


void test_case_insensitive_entry_lookup()
{
    const CdfTemporaryDirectory directory;
    const std::filesystem::path archive_path = directory.path / "fixture.cdf";
    CdfArchive *writer = create_cdf_writer(archive_path.string().c_str(), 4);
    require_cdf(writer != nullptr, "unable to create CDF fixture");

    const std::array<uint8_t, 3> bitmap{ 'B', 'M', 1 };
    const std::array<uint8_t, 2> wave{ 'W', 2 };
    const std::array<uint8_t, 2> unknown{ '?', 3 };
    const std::array<uint8_t, 1> empty{};
    require_cdf(append_cdf_writer_entry(writer, "UPPER.BMP", bitmap.data(), bitmap.size(), 0) != 0, "unable to write uppercase CDF entry");
    require_cdf(append_cdf_writer_entry(writer, "Mixedr.WAV", wave.data(), wave.size(), 0) != 0, "unable to write mixed-case CDF entry");
    require_cdf(append_cdf_writer_entry(writer, "UNKNOWN.DAT", unknown.data(), unknown.size(), 0) != 0, "unable to write unknown-type CDF entry");
    require_cdf(append_cdf_writer_entry(writer, "EMPTY.DAT", empty.data(), 0, 0) != 0, "unable to write zero-size CDF entry");
    finalize_cdf_writer(writer);

    CdfArchive *archive = open_cdf_archive(archive_path.string().c_str(), 0);
    require_cdf(archive != nullptr, "unable to reopen CDF fixture");

    CdfEntryInfo entry{};
    require_cdf(find_cdf_entry(archive, "upper.bmp", &entry) && entry.flags == 1 && entry.size == bitmap.size(), "uppercase CDF entry was not found case-insensitively");
    std::array<uint8_t, 3> read_bitmap{};
    require_cdf(read_cdf_entry(archive, entry, read_bitmap.data()) != 0 && read_bitmap == bitmap, "CDF entry data did not round trip");

    require_cdf(find_cdf_entry(archive, "MIXEDR.WAV", &entry) && entry.flags == 2 && entry.size == wave.size(), "mixed-case CDF entry was not found case-insensitively");
    require_cdf(find_cdf_entry(archive, "unknown.dat", &entry) && entry.flags == 0 && entry.size == unknown.size(), "type-zero CDF entry was treated as missing");
    require_cdf(find_cdf_entry(archive, "empty.dat", &entry) && entry.size == 0, "zero-size CDF entry was treated as missing");
    require_cdf(!find_cdf_entry(archive, "MISSING.DAT", &entry), "missing CDF entry was reported as present");
    close_cdf_archive(archive);
}

}


int main()
{
    try
    {
        freegag::test_case_insensitive_entry_lookup();
    }
    catch(const std::exception &exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }

    return 0;
}
