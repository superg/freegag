#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include "cdf_format.h"



namespace freegag
{

enum CdfError : uint32_t
{
    CDF_ERROR_NONE = 0,
    CDF_ERROR_READ_FAILED = 1,
    CDF_ERROR_WRITE_FAILED = 2,
    CDF_ERROR_STORAGE_FAILURE = 0x00010000,
    CDF_ERROR_ALLOCATION_FAILED = 0x00020000,
    CDF_ERROR_FILE_OPEN_FAILED = 0x01000000,
    CDF_ERROR_INVALID_FORMAT = 0x02000000
};

struct AsyncFileHost;
struct CdfArchive;

struct CdfEntryInfo
{
    uint16_t index;
    uint8_t flags;
    uint32_t size;
};


CdfArchive *open_cdf_archive(const std::filesystem::path &path, intptr_t alternate_stream);
bool find_cdf_entry(CdfArchive *archive, std::string_view name, CdfEntryInfo *result);
int read_uncompressed_cdf_entry(CdfArchive *archive, uint16_t entry_index, void *destination);
int read_compressed_cdf_entry(CdfArchive *archive, uint16_t entry_index, void *destination);
int read_cdf_entry(CdfArchive *archive, const CdfEntryInfo &entry, void *destination);
uint32_t close_cdf_archive(CdfArchive *archive);
int initialize_cdf_index(CdfArchive *archive);
uint32_t write_uncompressed_cdf_entry(CdfArchive *archive, const void *data);
uint32_t write_compressed_cdf_index(CdfArchive *archive);
uint32_t write_compressed_cdf_entry(CdfArchive *archive, const void *data);
uint32_t finalize_cdf_writer(CdfArchive *archive);
uint32_t append_cdf_writer_entry(CdfArchive *archive, std::string_view name, const void *data, uint32_t size, int compressed);
CdfArchive *create_cdf_writer(const std::filesystem::path &path, uint32_t capacity);
uint32_t get_cdf_error(CdfArchive *archive);
void *open_cdf_entry_async_record(CdfArchive *archive, AsyncFileHost *host, const CdfEntryInfo &entry);
uint32_t write_comment_cdf_package(const std::filesystem::path &path, std::optional<std::string_view> comment, const void *bitmap, std::optional<std::string_view> configuration);

}
