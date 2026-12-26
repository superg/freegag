#include "save_load.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <vector>
#include "application.h"
#include "cdf_archive.h"
#include "display_host.h"
#include "display_scene.h"
#include "media.h"
#include "portable_string.h"
#include "resource.h"
#include "runtime.h"
#include "runtime_model.h"
#include "runtime_tree.h"
#include "script.h"
#include "text.h"



namespace freegag
{

constexpr uintptr_t previous_save_message = 2100;
constexpr uintptr_t next_save_message = 2101;
constexpr uintptr_t load_save_message = 2102;
constexpr uintptr_t begin_save_name_input_message = 2103;
constexpr uintptr_t finish_save_name_input_message = 2104;
constexpr uintptr_t initialize_save_screen_message = 2105;
constexpr uintptr_t exit_save_screen_message = 2106;
constexpr uint32_t preview_width = 320;
constexpr uint32_t preview_height = 240;
constexpr uint32_t caption_width = 304;
constexpr uint32_t caption_height = 28;
constexpr uint32_t max_save_name_characters = 15;
constexpr uint32_t save_name_text_color = 208;
constexpr uint32_t save_name_frame_color = 96;

struct ScriptedSaveLoadController
{
    enum class InputCompletion
    {
        submit,
        previous,
        next,
        exit
    };

    SaveLoadScreenMode mode;
    bool pending;
    SaveFileNamingPolicy naming;
    RuntimeTreeNode *tree;
    RuntimeTreeSceneLink *preview_layer;
    RuntimeTreeSceneLink *caption_layer;
    ArchiveCommentCollection saves;
    uint32_t selection;
    std::string game_user_directory;
    std::string current_name;
    bool editing;
    bool completion_requested;
    InputCompletion input_completion;
    std::span<const uint8_t> snapshot;
    const std::string *script_state;
};

bool save_file_exists(const std::filesystem::path &path)
{
    std::error_code error;

    return std::filesystem::is_regular_file(path, error);
}

ScriptedSaveLoadController controller{};

const SaveFileNamingPolicy &get_save_file_naming_policy(const ApplicationState &state)
{
    static constexpr SaveFileNamingPolicy gag{ "AutoSave.cdf", "GAG", ".GSF" };
    static constexpr SaveFileNamingPolicy gary{ "Auto.gsv", "GARY", ".GSV" };

    return state.gary ? gary : gag;
}


bool parse_manual_save_file_name(std::string_view file_name, const SaveFileNamingPolicy &policy, uint32_t *identifier)
{
    const size_t prefix_length = policy.manual_save_prefix.size();
    const size_t extension_length = policy.manual_save_extension.size();
    if(file_name.size() <= prefix_length + extension_length || !strings_equal_case_insensitive(file_name.substr(0, prefix_length), policy.manual_save_prefix)
        || !strings_equal_case_insensitive(file_name.substr(file_name.size() - extension_length), policy.manual_save_extension))
    {
        return false;
    }

    uint32_t value;
    const std::string_view digits = file_name.substr(prefix_length, file_name.size() - prefix_length - extension_length);
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if(error != std::errc() || end != digits.data() + digits.size())
        return false;
    if(identifier != nullptr)
        *identifier = value;

    return true;
}


RuntimeTreeSceneLink *find_tree_scene_link(RuntimeTreeNode *tree, std::string_view name)
{
    if(tree == nullptr)
        return nullptr;
    for(RuntimeTreeSceneLink *link = tree->scene_link_head; link != nullptr; link = link->next)
    {
        if(strings_equal_case_insensitive(link->name, name))
            return link;
        if(link == tree->scene_link_tail)
            break;
    }
    for(RuntimeTreeNode *child = tree->child; child != nullptr; child = child->next)
    {
        RuntimeTreeSceneLink *link = find_tree_scene_link(child, name);
        if(link != nullptr)
            return link;
    }

    return nullptr;
}


void activate_scripted_layer(RuntimeTreeSceneLink *link)
{
    if(link == nullptr || link->scene_identifier == 0)
        return;
    activate_display_scene_node(link->scene_identifier);
}


void prepare_caption_layer(RuntimeTreeSceneLink *link)
{
    if(link == nullptr || link->scene_identifier == 0)
        return;
    auto *scene = (DisplaySceneNode *)(uintptr_t)link->scene_identifier;
    const PaletteEntry *palette = get_display_palette_entries();
    if(palette != nullptr)
        configure_display_scene_palette(scene, (const uint32_t *)palette, 256);
    activate_scripted_layer(link);
}

struct DecodedPreview
{
    const BitmapColor *palette;
    const uint8_t *pixels;
};

bool validate_preview(const uint8_t *data, uint32_t size, DecodedPreview *preview)
{
    if(data == nullptr || preview == nullptr || size < sizeof(BitmapFileHeader) + sizeof(BitmapInfoHeader))
        return false;
    const BitmapFileHeader file_header = decode_bitmap_file_header(data);
    const BitmapInfoHeader info_header = decode_bitmap_info_header(data + sizeof(BitmapFileHeader));
    constexpr uint32_t palette_offset = sizeof(BitmapFileHeader) + sizeof(BitmapInfoHeader);
    constexpr uint32_t palette_bytes = 256 * sizeof(BitmapColor);
    constexpr uint32_t pixel_bytes = preview_width * preview_height;
    if(file_header.bfType != 0x4d42 || info_header.biSize != sizeof(BitmapInfoHeader) || info_header.biWidth != (int32_t)preview_width || info_header.biHeight != (int32_t)preview_height
        || info_header.biPlanes != 1 || info_header.biBitCount != 8 || info_header.biCompression != 0 || file_header.bfOffBits < palette_offset + palette_bytes || file_header.bfOffBits > size
        || pixel_bytes > size - file_header.bfOffBits || (file_header.bfSize != 0 && (file_header.bfSize > size || file_header.bfSize < file_header.bfOffBits + pixel_bytes)))
    {
        return false;
    }

    preview->palette = (const BitmapColor *)(data + palette_offset);
    preview->pixels = data + file_header.bfOffBits;

    return true;
}


void prepare_preview_palette(const DecodedPreview &preview, uint32_t *palette)
{
    for(uint32_t index = 0; index < 256; ++index)
        palette[index] = (uint32_t)preview.palette[index].rgbRed | ((uint32_t)preview.palette[index].rgbGreen << 8) | ((uint32_t)preview.palette[index].rgbBlue << 16);
}


bool copy_preview_pixels(const DecodedPreview &preview, DisplaySceneNode *scene)
{
    if(scene == nullptr || scene->width != (int32_t)preview_width || scene->height != (int32_t)preview_height)
        return false;

    const uint32_t destination_bits = scene->rectangle_callback_format.bits_per_pixel;
    if(destination_bits == 8)
    {
        auto *destination = (uint8_t *)(uintptr_t)scene->callback_first_position;
        for(uint32_t y = 0; y < preview_height; ++y)
        {
            const uint8_t *source = preview.pixels + (preview_height - y - 1) * preview_width;
            uint8_t *row = destination + y * scene->sync_secondary_position;
            std::memcpy(row, source, preview_width);
        }
        return true;
    }
    if(destination_bits == 32)
    {
        uint32_t mapping[256];
        for(uint32_t index = 0; index < 256; ++index)
            mapping[index] = 0xff000000u | (uint32_t)preview.palette[index].rgbRed << 16 | (uint32_t)preview.palette[index].rgbGreen << 8 | preview.palette[index].rgbBlue;
        auto *destination = (uint8_t *)(uintptr_t)scene->callback_first_position;
        for(uint32_t y = 0; y < preview_height; ++y)
        {
            const uint8_t *source = preview.pixels + (preview_height - y - 1) * preview_width;
            auto *row = (uint32_t *)(destination + y * scene->sync_secondary_position);
            for(uint32_t x = 0; x < preview_width; ++x)
                row[x] = mapping[source[x]];
        }
        return true;
    }

    return false;
}


void clear_scene(RuntimeTreeSceneLink *link)
{
    if(link == nullptr || link->scene_identifier == 0)
        return;
    auto *scene = (DisplaySceneNode *)(uintptr_t)link->scene_identifier;
    const uint32_t begin_result = begin_display_scene_update(link->scene_identifier);
    if(begin_result != 0)
        return;
    std::memset((void *)(uintptr_t)scene->callback_first_position, 0, (size_t)scene->sync_secondary_position * (size_t)scene->height);
    DisplayRectangle rectangle{ 0, 0, scene->width, scene->height };
    DisplaySceneDescriptor descriptor{ 0, 0, (int16_t)scene->width, (int16_t)scene->height, scene->callback_first_position };
    const DisplayRectangleTransform transform{ descriptor.x, descriptor.y, (uint16_t)descriptor.width, (uint16_t)descriptor.height };
    end_display_scene_update(link->scene_identifier, &transform, &rectangle);
}


void render_preview_data(const uint8_t *data, uint32_t size)
{
    if(controller.preview_layer == nullptr || controller.preview_layer->scene_identifier == 0)
        return;
    auto *scene = (DisplaySceneNode *)(uintptr_t)controller.preview_layer->scene_identifier;
    DecodedPreview preview{};
    const bool valid = validate_preview(data, size, &preview);
    if(!valid || scene->width != (int32_t)preview_width || scene->height != (int32_t)preview_height)
        return;
    if(scene->rectangle_callback_format.bits_per_pixel == 8)
    {
        uint32_t palette[256];
        prepare_preview_palette(preview, palette);
        const bool palette_result = configure_display_scene_palette(scene, palette, 256);
        if(!palette_result)
            return;
    }
    const uint32_t begin_result = begin_display_scene_update(controller.preview_layer->scene_identifier);
    if(begin_result != 0)
        return;
    const bool copied = copy_preview_pixels(preview, scene);
    if(copied)
    {
        DisplayRectangle rectangle{ 0, 0, scene->width, scene->height };
        DisplaySceneDescriptor descriptor{ 0, 0, (int16_t)scene->width, (int16_t)scene->height, scene->callback_first_position };
        const DisplayRectangleTransform transform{ descriptor.x, descriptor.y, (uint16_t)descriptor.width, (uint16_t)descriptor.height };
        end_display_scene_update(controller.preview_layer->scene_identifier, &transform, &rectangle);
    }
    else
    {
        end_display_scene_update(controller.preview_layer->scene_identifier, nullptr, nullptr);
    }
}


void render_preview()
{
    clear_scene(controller.preview_layer);
    if(controller.preview_layer == nullptr || controller.preview_layer->scene_identifier == 0)
        return;
    if(controller.mode == SaveLoadScreenMode::SAVE)
    {
        render_preview_data(controller.snapshot.data(), (uint32_t)controller.snapshot.size());
        return;
    }
    if(controller.selection >= controller.saves.entries.size())
        return;
    CdfArchive *archive = open_cdf_archive(controller.saves.entries[controller.selection].path, 0);
    if(archive == nullptr)
        return;
    CdfEntryInfo entry;
    const bool found = find_cdf_entry(archive, "COMMENT.BMP", &entry);
    const uint32_t size = found ? entry.size : 0;
    constexpr uint32_t minimum_size = sizeof(BitmapFileHeader) + sizeof(BitmapInfoHeader) + 256 * sizeof(BitmapColor) + preview_width * preview_height;
    if(size < minimum_size || size > 16 * 1024 * 1024)
    {
        close_cdf_archive(archive);
        return;
    }
    std::vector<uint8_t> data(size);
    const bool read = read_cdf_entry(archive, entry, data.data()) != 0;
    close_cdf_archive(archive);
    if(read)
        render_preview_data(data.data(), size);
}


std::string prepare_display_name(std::string_view source)
{
    std::string display(source.substr(0, max_save_name_characters));
    if(source.size() > max_save_name_characters)
        display += "...";

    return display;
}


bool prepare_caption_text(std::string_view source, void *font_identity, std::string &caption, RuntimeStandaloneTextState *text_state)
{
    caption = prepare_display_name(source);

    return !caption.empty() && initialize_runtime_standalone_text(caption, 0, 0, font_identity, save_name_text_color, save_name_frame_color, text_state) != 0;
}


void render_caption()
{
    clear_scene(controller.caption_layer);
    if(controller.caption_layer == nullptr || controller.caption_layer->scene_identifier == 0 || controller.editing)
        return;
    const std::string_view source = controller.mode == SaveLoadScreenMode::SAVE
                                      ? std::string_view(controller.current_name)
                                      : (controller.selection < controller.saves.entries.size() ? std::string_view(controller.saves.entries[controller.selection].comment) : std::string_view());
    if(source.empty())
        return;
    RuntimeFixedNameListNode *font_node = find_runtime_fixed_name_list_node("SaveCaption");
    RuntimeLockRecord *font_record = font_node == nullptr ? nullptr : acquire_runtime_lock_record(font_node->resource_identity);
    if(font_record == nullptr)
        return;
    void *font_identity = font_record->identity_context;
    std::string caption;
    RuntimeStandaloneTextState text_state{};
    if(!prepare_caption_text(source, font_identity, caption, &text_state))
    {
        release_runtime_lock_record(font_record);
        return;
    }
    if(begin_display_scene_update(controller.caption_layer->scene_identifier) == 0)
    {
        auto *scene = (DisplaySceneNode *)(uintptr_t)controller.caption_layer->scene_identifier;
        DisplaySceneDescriptor descriptor{ 0, 0, (int16_t)caption_width, (int16_t)caption_height, scene->callback_first_position };
        draw_runtime_standalone_text(&text_state, &descriptor);
        DisplayRectangle rectangle{ 0, 0, scene->width, scene->height };
        const DisplayRectangleTransform transform{ descriptor.x, descriptor.y, (uint16_t)descriptor.width, (uint16_t)descriptor.height };
        end_display_scene_update(controller.caption_layer->scene_identifier, &transform, &rectangle);
    }
    release_runtime_lock_record(font_record);
}


void render_selection()
{
    render_preview();
    render_caption();
}


void set_script_boolean(std::string_view field, bool enabled)
{
    const ScriptValue script_boolean_value = enabled ? SCRIPT_BOOLEAN_TRUE : SCRIPT_BOOLEAN_FALSE;
    resolve_state_field_reference("SL", field, script_boolean_value);
}


void update_current_name_from_selection()
{
    controller.current_name.clear();
    if(controller.selection < controller.saves.entries.size())
        controller.current_name = controller.saves.entries[controller.selection].comment;
}


void reset_controller()
{
    controller = {};
}


bool change_selection(int32_t delta)
{
    if(controller.saves.entries.empty())
        return false;
    const int32_t count = (int32_t)controller.saves.entries.size();
    controller.selection = (uint32_t)(((int32_t)controller.selection + delta + count) % count);
    update_current_name_from_selection();
    if(controller.mode == SaveLoadScreenMode::LOAD)
        render_selection();
    else
        render_caption();

    return true;
}


bool parse_automatic_save_number(std::string_view name, uint64_t *number)
{
    if(number == nullptr || name.size() <= 4 || !strings_equal_case_insensitive(name.substr(0, 4), "save"))
        return false;
    uint64_t value;
    const std::string_view digits = name.substr(4);
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if(error != std::errc() || end != digits.data() + digits.size())
        return false;
    *number = value;

    return true;
}


std::optional<std::string> prepare_automatic_save_name()
{
    uint64_t maximum = 0;
    for(const ArchiveCommentEntry &entry : controller.saves.entries)
    {
        uint64_t value;
        if(parse_automatic_save_number(entry.comment, &value))
            maximum = std::max(maximum, value);
    }
    if(maximum == std::numeric_limits<uint64_t>::max())
        return std::nullopt;

    return "save" + std::to_string(maximum + 1);
}


const ArchiveCommentEntry *find_save_by_name(std::string_view name)
{
    for(size_t index = controller.saves.entries.size(); index != 0; --index)
        if(strings_equal_case_insensitive(controller.saves.entries[index - 1].comment, name))
            return &controller.saves.entries[index - 1];

    return nullptr;
}


std::optional<std::filesystem::path> prepare_new_save_path()
{
    uint32_t identifier = controller.saves.next_identifier;
    for(;;)
    {
        std::string digits = std::to_string(identifier);
        if(digits.size() < 3)
            digits.insert(0, 3 - digits.size(), '0');
        const std::string file_name = std::string(controller.naming.manual_save_prefix) + digits + std::string(controller.naming.manual_save_extension);
        const std::filesystem::path save_path = std::filesystem::path(controller.game_user_directory) / file_name;
        if(!save_file_exists(save_path))
            return save_path;
        if(identifier == runtime_infinite_wait)
            return std::nullopt;
        ++identifier;
    }
}


bool save_current_state(ApplicationState &state, std::string_view requested_name)
{
    std::string name(requested_name);
    if(name.empty())
    {
        const std::optional<std::string> automatic_name = prepare_automatic_save_name();
        if(!automatic_name)
            return false;
        name = *automatic_name;
    }

    std::filesystem::path path;
    const ArchiveCommentEntry *matching = find_save_by_name(name);
    if(matching != nullptr)
        path = matching->path;
    else
    {
        const std::optional<std::filesystem::path> new_path = prepare_new_save_path();
        if(!new_path)
            return false;
        path = *new_path;
    }

    controller.current_name = name;
    if(!write_synchronized_cdf_package(path, controller.current_name, controller.snapshot.empty() ? nullptr : controller.snapshot.data(),
           controller.script_state == nullptr ? std::nullopt : std::optional<std::string_view>(*controller.script_state)))
    {
        render_caption();
        return false;
    }
    state.flags = (state.flags & ~APPLICATION_LOAD_DISABLED) | APPLICATION_PREFERENCES_CHANGED;
    set_script_boolean("CLOSE", true);

    return true;
}


void request_input_completion(ScriptedSaveLoadController::InputCompletion completion)
{
    if(controller.completion_requested)
        return;
    controller.completion_requested = true;
    controller.input_completion = completion;
    enqueue_runtime_byte('\r');
}


void finish_save_name_input(ApplicationState &state, std::string_view input)
{
    controller.editing = false;
    controller.completion_requested = false;
    switch(controller.input_completion)
    {
    case ScriptedSaveLoadController::InputCompletion::previous:
        change_selection(-1);
        break;

    case ScriptedSaveLoadController::InputCompletion::next:
        change_selection(1);
        break;

    case ScriptedSaveLoadController::InputCompletion::exit:
        set_script_boolean("CLOSE", true);
        break;

    case ScriptedSaveLoadController::InputCompletion::submit:
        controller.current_name = input;
        save_current_state(state, controller.current_name);
        break;
    }
    controller.input_completion = ScriptedSaveLoadController::InputCompletion::submit;
}


uint32_t enumerate_archive_comment_entries(const std::filesystem::path &game_user_directory, const SaveFileNamingPolicy &policy, ArchiveCommentCollection &collection)
{
    collection = {};
    std::error_code error;
    std::vector<std::filesystem::path> files;
    for(std::filesystem::directory_iterator entry(game_user_directory, error), end; !error && entry != end; entry.increment(error))
    {
        if(!entry->is_regular_file(error))
        {
            error.clear();
            continue;
        }
        const std::string file_name = entry->path().filename().generic_string();
        if(parse_manual_save_file_name(file_name, policy, nullptr))
            files.push_back(entry->path());
    }
    if(files.empty())
        return ARCHIVE_COMMENT_ENUMERATION_EMPTY;
    std::sort(files.begin(), files.end(),
        [](const std::filesystem::path &left, const std::filesystem::path &right)
        {
            const std::string left_name = left.filename().generic_string();
            const std::string right_name = right.filename().generic_string();

            return compare_ascii_case_insensitive(left_name, right_name) < 0;
        });

    for(const std::filesystem::path &file : files)
    {
        const std::string file_name = file.filename().generic_string();
        CdfArchive *archive = open_cdf_archive(file, 0);
        if(archive == nullptr)
        {
            if(get_cdf_error(nullptr) == CDF_ERROR_STORAGE_FAILURE)
            {
                collection = {};
                std::filesystem::remove(file, error);
                return ARCHIVE_COMMENT_ENUMERATION_FAILED;
            }
            continue;
        }

        CdfEntryInfo comment_entry;
        const bool comment_found = find_cdf_entry(archive, "COMMENT.TXT", &comment_entry);
        const uint32_t comment_size = comment_found ? comment_entry.size : UINT32_MAX;
        if(comment_size != UINT32_MAX)
        {
            std::vector<char> comment(comment_size + 1);
            if(read_cdf_entry(archive, comment_entry, comment.data()) != 0)
            {
                ArchiveCommentEntry &entry = collection.entries.emplace_back();
                entry.path = file;
                entry.comment.assign(comment.data(), (size_t)std::distance(comment.begin(), std::find(comment.begin(), comment.end(), '\0')));
                entry.file_name = file_name;
                parse_manual_save_file_name(file_name, policy, &entry.numeric_identifier);
                if(entry.numeric_identifier == std::numeric_limits<uint32_t>::max())
                    collection.next_identifier = entry.numeric_identifier;
                else if(entry.numeric_identifier >= collection.next_identifier)
                    collection.next_identifier = entry.numeric_identifier + 1;
            }
        }
        close_cdf_archive(archive);
    }

    if(collection.entries.empty())
        return ARCHIVE_COMMENT_ENUMERATION_EMPTY;
    std::sort(collection.entries.begin(), collection.entries.end(),
        [](const ArchiveCommentEntry &left, const ArchiveCommentEntry &right) { return compare_ascii_case_insensitive(left.file_name, right.file_name) < 0; });

    return ARCHIVE_COMMENT_ENUMERATION_SUCCESS;
}


std::string_view save_load_screen_section(SaveLoadScreenMode mode)
{
    return mode == SaveLoadScreenMode::SAVE ? "SAVE" : "LOAD";
}


bool request_scripted_save_load_screen(const ApplicationState &state, SaveLoadScreenMode mode)
{
    reset_controller();
    controller.mode = mode;
    controller.pending = true;
    controller.input_completion = ScriptedSaveLoadController::InputCompletion::submit;
    controller.naming = get_save_file_naming_policy(state);
    controller.game_user_directory = state.game_user_directory;
    const uint32_t enumeration_result = enumerate_archive_comment_entries(controller.game_user_directory, controller.naming, controller.saves);
    if(mode == SaveLoadScreenMode::LOAD && enumeration_result != ARCHIVE_COMMENT_ENUMERATION_SUCCESS)
    {
        controller.pending = false;
        return false;
    }
    if(mode == SaveLoadScreenMode::SAVE && enumeration_result != ARCHIVE_COMMENT_ENUMERATION_SUCCESS && enumeration_result != ARCHIVE_COMMENT_ENUMERATION_EMPTY)
    {
        controller.pending = false;
        return false;
    }
    if(!controller.saves.entries.empty())
    {
        controller.selection = (uint32_t)controller.saves.entries.size() - 1;
        update_current_name_from_selection();
    }
    if(mode == SaveLoadScreenMode::SAVE)
    {
        if(!state.snapshot)
        {
            reset_controller();
            return false;
        }
        controller.snapshot = std::span<const uint8_t>(state.snapshot->preview);
        controller.script_state = state.script_state;
    }
    const std::string section(save_load_screen_section(mode));
    set_runtime_paths_once("SAVELOAD.CFG", section);

    return true;
}


bool handle_scripted_save_load_message(ApplicationState &state, uintptr_t message)
{
    if(message == previous_save_message)
    {
        if(controller.mode == SaveLoadScreenMode::SAVE && controller.editing)
        {
            if(controller.saves.entries.size() > 1)
                request_input_completion(ScriptedSaveLoadController::InputCompletion::previous);
        }
        else
        {
            change_selection(-1);
        }
        return true;
    }
    if(message == next_save_message)
    {
        if(controller.mode == SaveLoadScreenMode::SAVE && controller.editing)
        {
            if(controller.saves.entries.size() > 1)
                request_input_completion(ScriptedSaveLoadController::InputCompletion::next);
        }
        else
        {
            change_selection(1);
        }
        return true;
    }
    if(message == load_save_message)
    {
        if(controller.mode == SaveLoadScreenMode::LOAD)
        {
            if(controller.selection < controller.saves.entries.size())
            {
                const std::string path = controller.saves.entries[controller.selection].path.generic_string();
                finish_application_state_load(state, path);
            }
        }
        else if(controller.editing)
        {
            request_input_completion(ScriptedSaveLoadController::InputCompletion::submit);
        }
        else
        {
            save_current_state(state, controller.current_name);
        }
        return true;
    }
    if(message == begin_save_name_input_message)
    {
        set_script_boolean("CLOSE", false);
        controller.editing = true;
        controller.completion_requested = false;
        controller.input_completion = ScriptedSaveLoadController::InputCompletion::submit;
        clear_scene(controller.caption_layer);
        return true;
    }
    if(message == finish_save_name_input_message)
    {
        RuntimeInputText input = take_runtime_input_text();
        finish_save_name_input(state, input);
        return true;
    }
    if(message == initialize_save_screen_message)
    {
        set_script_boolean("CLOSE", false);
        set_script_boolean("EMPTY", controller.saves.entries.empty());
        render_preview();
        return true;
    }
    if(message == exit_save_screen_message)
    {
        if(controller.editing)
            request_input_completion(ScriptedSaveLoadController::InputCompletion::exit);
        else if(controller.mode == SaveLoadScreenMode::SAVE)
            set_script_boolean("CLOSE", true);
        return true;
    }

    return false;
}


void on_scripted_save_load_tree_rebuilt(RuntimeTreeNode *tree)
{
    if(!controller.pending)
        return;
    if(tree == nullptr || !strings_equal_case_insensitive(tree->name, save_load_screen_section(controller.mode)))
        return;
    controller.pending = false;
    controller.tree = tree;
    controller.preview_layer = find_tree_scene_link(tree, "SavePreview");
    controller.caption_layer = find_tree_scene_link(tree, "SaveCaption");
    activate_scripted_layer(controller.preview_layer);
    prepare_caption_layer(controller.caption_layer);
    render_selection();
}


void on_scripted_save_load_tree_resources_destroyed(RuntimeTreeNode *tree)
{
    if(tree != nullptr && tree == controller.tree)
        reset_controller();
}

}
