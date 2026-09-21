#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>



namespace freegag
{

class ArchiveContentIndex
{
public:
    explicit ArchiveContentIndex(const std::filesystem::path &directory);


    std::optional<std::string> find(const std::vector<uint8_t> &content) const;


    void add(const std::filesystem::path &path, const std::vector<uint8_t> &content);

private:
    struct Key
    {
        uintmax_t size;
        uint64_t hash;

        bool operator==(const Key &) const = default;
    };

    struct KeyHash
    {
        size_t operator()(const Key &key) const;
    };

    static Key hash_file(const std::filesystem::path &path);


    static Key hash_content(const std::vector<uint8_t> &content);

    std::unordered_map<Key, std::vector<std::filesystem::path>, KeyHash> files_;
};

bool archive_bitmap_content(const std::vector<uint8_t> &content);


bool archive_wave_content(const std::vector<uint8_t> &content);


std::string make_archive_collision_name(std::string_view logical_name, std::string_view collision_suffix, std::string_view added_extension);

}
