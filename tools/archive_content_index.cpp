#include "archive_content_index.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <stdexcept>
#include <string_view>



namespace freegag
{

constexpr uint64_t kFnvOffset = 14695981039346656037ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

bool archive_index_ends_with_ascii_case_insensitive(std::string_view text, std::string_view suffix)
{
    if(text.size() < suffix.size())
        return false;
    text.remove_prefix(text.size() - suffix.size());
    for(size_t index = 0; index < suffix.size(); ++index)
    {
        const auto left = static_cast<unsigned char>(text[index]);
        const auto right = static_cast<unsigned char>(suffix[index]);
        if(std::tolower(left) != std::tolower(right))
            return false;
    }
    return true;
}


std::string archive_index_ascii_case_fold(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return text;
}


uint64_t archive_index_update_hash(uint64_t hash, const uint8_t *data, size_t size)
{
    for(size_t index = 0; index < size; ++index)
    {
        hash ^= data[index];
        hash *= kFnvPrime;
    }
    return hash;
}


ArchiveContentIndex::Key ArchiveContentIndex::hash_file(const std::filesystem::path &path)
{
    const uintmax_t size = std::filesystem::file_size(path);
    std::ifstream stream(path, std::ios::binary);
    if(!stream)
        throw std::runtime_error("could not index existing resource: " + path.string());
    std::array<uint8_t, 0x10000> buffer{};
    uint64_t hash = kFnvOffset;
    uintmax_t position = 0;
    while(position < size)
    {
        const size_t count = static_cast<size_t>(std::min<uintmax_t>(buffer.size(), size - position));
        stream.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(count));
        if(!stream)
            throw std::runtime_error("could not index existing resource: " + path.string());
        hash = archive_index_update_hash(hash, buffer.data(), count);
        position += count;
    }
    return { size, hash };
}


ArchiveContentIndex::Key ArchiveContentIndex::hash_content(const std::vector<uint8_t> &content)
{
    return { content.size(), archive_index_update_hash(kFnvOffset, content.data(), content.size()) };
}


bool archive_index_file_matches(const std::filesystem::path &path, const std::vector<uint8_t> &expected)
{
    std::error_code error;
    if(std::filesystem::file_size(path, error) != expected.size() || error)
        return false;
    std::ifstream stream(path, std::ios::binary);
    if(!stream)
        throw std::runtime_error("could not compare existing resource: " + path.string());
    std::array<uint8_t, 0x10000> buffer{};
    size_t position = 0;
    while(position < expected.size())
    {
        const size_t count = std::min(buffer.size(), expected.size() - position);
        stream.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(count));
        if(!stream)
            throw std::runtime_error("could not compare existing resource: " + path.string());
        if(!std::equal(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count), expected.begin() + static_cast<std::ptrdiff_t>(position)))
            return false;
        position += count;
    }
    return true;
}


bool archive_index_is_indexable_file(const std::filesystem::directory_entry &entry)
{
    const std::filesystem::file_status status = entry.symlink_status();
    if(!std::filesystem::is_regular_file(status))
        return false;
    const std::string name = entry.path().filename().string();
    if(archive_index_ends_with_ascii_case_insensitive(name, ".manifest"))
        return false;
    return !(name.starts_with(".cdf_archive_tool.") || name.starts_with(".sfs_archive_tool.")) || !archive_index_ends_with_ascii_case_insensitive(name, ".tmp");
}


size_t ArchiveContentIndex::KeyHash::operator()(const Key &key) const
{
    const uint64_t mixed = key.hash ^ (static_cast<uint64_t>(key.size) + 0x9e3779b97f4a7c15ull + (key.hash << 6) + (key.hash >> 2));
    return static_cast<size_t>(mixed);
}


ArchiveContentIndex::ArchiveContentIndex(const std::filesystem::path &directory)
{
    std::vector<std::filesystem::path> paths;
    for(const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(directory))
        if(archive_index_is_indexable_file(entry))
            paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end(),
        [](const std::filesystem::path &left, const std::filesystem::path &right)
        {
            const std::string left_name = left.filename().string();
            const std::string right_name = right.filename().string();
            const std::string left_folded = archive_index_ascii_case_fold(left_name);
            const std::string right_folded = archive_index_ascii_case_fold(right_name);
            return left_folded == right_folded ? left_name < right_name : left_folded < right_folded;
        });
    for(const std::filesystem::path &path : paths)
        files_[hash_file(path)].push_back(path);
}


std::optional<std::string> ArchiveContentIndex::find(const std::vector<uint8_t> &content) const
{
    const auto position = files_.find(hash_content(content));
    if(position == files_.end())
        return std::nullopt;
    for(const std::filesystem::path &path : position->second)
        if(archive_index_file_matches(path, content))
            return path.filename().string();
    return std::nullopt;
}


void ArchiveContentIndex::add(const std::filesystem::path &path, const std::vector<uint8_t> &content)
{
    files_[hash_content(content)].push_back(path);
}


bool archive_bitmap_content(const std::vector<uint8_t> &content)
{
    return content.size() >= 2 && content[0] == 'B' && content[1] == 'M';
}


bool archive_wave_content(const std::vector<uint8_t> &content)
{
    static constexpr std::array<uint8_t, 8> signature{ 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' };
    return content.size() >= 16 && std::equal(signature.begin(), signature.end(), content.begin() + 8);
}


std::string make_archive_collision_name(std::string_view logical_name, std::string_view collision_suffix, std::string_view added_extension)
{
    const std::filesystem::path logical_path(logical_name);
    return logical_path.stem().string() + "." + std::string(collision_suffix) + logical_path.extension().string() + std::string(added_extension);
}

}
