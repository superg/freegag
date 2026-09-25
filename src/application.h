#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>
#include "runtime_types.h"



namespace freegag
{

inline constexpr std::string_view gary_archive_file_name = "GARY.CDF";
inline constexpr std::string_view gag01_archive_file_name = "GAG01.CDF";
inline constexpr std::string_view gag02_archive_file_name = "GAG02.CDF";

void dispatch_application_action(ApplicationState &state, ApplicationAction action);
bool initialize_graphics_host(std::string_view game_data_directory, int16_t width, uint16_t height, std::string_view window_title);
void set_runtime_script_property(ScriptRuntimeProperty property, RuntimeGenericResourceNode *value);
void get_runtime_script_property(ScriptRuntimeProperty property, void **value, void *result);
void initialize_gag_application(ApplicationState &state, std::string_view game_user_directory, std::string_view game_data_directory, std::string_view startup_cdf, std::string_view startup_script,
    bool gary);
void destroy_gag_application(ApplicationState &state);
uint32_t initialize_runtime_media_backend();
uint32_t initialize_runtime_generic_backend();
uint32_t shutdown_runtime_generic_backend();
uint32_t initialize_async_file_subsystem();
void set_script_runtime_root_if_valid(ScriptRuntimeRoot *root);
void set_runtime_named_node_enabled(void *identity, int enabled);
void set_game_cursor_active(ApplicationState &state, int active);
void finish_credits_state(ApplicationState &state, RuntimeTreeNode *tree);
void update_application_window_layout(const ApplicationState &state);
void restore_application_display(ApplicationState &state);
void process_state_activation(ApplicationState &state, RuntimeTreeNode *tree);
void finish_application_state_load(ApplicationState &state, const std::filesystem::path &path);
bool write_synchronized_cdf_package(const std::filesystem::path &path, std::optional<std::string_view> comment, const uint8_t *bitmap, std::optional<std::string_view> script_state);
uint32_t shutdown_runtime_media_backend();
void set_runtime_paths_once(std::string_view first_path, std::string_view second_path);
std::vector<uint8_t> capture_save_game_bitmap(bool half_resolution);
void clear_runtime_display();
void clear_runtime_active_flag(ApplicationState &state);
void clear_application_lock_flag(ApplicationState &state);

}
