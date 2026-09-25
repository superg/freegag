#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>



namespace freegag
{

struct ApplicationState;
struct DisplaySceneNode;
struct RuntimeTreeNode;

struct SaveFileNamingPolicy
{
    std::string_view auto_save_file_name;
    std::string_view manual_save_prefix;
    std::string_view manual_save_extension;
};

struct ArchiveCommentEntry
{
    std::filesystem::path path;
    std::string comment;
    uint32_t numeric_identifier;
    std::string file_name;
};

struct ArchiveCommentCollection
{
    std::vector<ArchiveCommentEntry> entries;
    uint32_t next_identifier;
};

enum class SaveLoadScreenMode
{
    LOAD,
    SAVE
};

enum ArchiveCommentEnumerationResult : uint32_t
{
    ARCHIVE_COMMENT_ENUMERATION_SUCCESS = 0,
    ARCHIVE_COMMENT_ENUMERATION_EMPTY = 2,
    ARCHIVE_COMMENT_ENUMERATION_FAILED = 0x00010000
};

const SaveFileNamingPolicy &get_save_file_naming_policy(const ApplicationState &state);
bool parse_manual_save_file_name(std::string_view file_name, const SaveFileNamingPolicy &policy, uint32_t *identifier);
uint32_t enumerate_archive_comment_entries(const std::filesystem::path &game_user_directory, const SaveFileNamingPolicy &policy, ArchiveCommentCollection &collection);
std::string_view save_load_screen_section(SaveLoadScreenMode mode);
bool request_scripted_save_load_screen(const ApplicationState &state, SaveLoadScreenMode mode);
bool handle_scripted_save_load_message(ApplicationState &state, uintptr_t message);
void on_scripted_save_load_tree_rebuilt(RuntimeTreeNode *tree);
void on_scripted_save_load_tree_resources_destroyed(RuntimeTreeNode *tree);

}
