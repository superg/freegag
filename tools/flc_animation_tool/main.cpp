#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "custom_codec.h"
#include "portable_path.h"



namespace flc_animation_tool
{

constexpr size_t kHeaderSize = 128;
constexpr uint16_t kFlicSignature = 0xaf12;
constexpr uint16_t kPrefixSignature = 0xf100;
constexpr uint16_t kFrameSignature = 0xf1fa;
constexpr uint16_t kPaletteChunk = 4;
constexpr uint16_t kCustomChunk = 5;
constexpr uint16_t kDeltaChunk = 7;
constexpr uint16_t kCountedCustomChunk = 8;
constexpr uint16_t kByteRunChunk = 15;
constexpr uint16_t kCopyChunk = 16;
constexpr uint16_t kPostageStampChunk = 18;
constexpr uint16_t kInitialAudioChunk = 0x200;
constexpr uint16_t kAudioChunk = 0x300;
constexpr uint16_t kStopAudioChunk = 0x400;
constexpr uint16_t kAudioFormatChunk = 0x600;
constexpr int kFrameNumberWidth = 4;
// MR2403 frame 283 retains a complete authored SS2 delta with these two structural words cleared.
constexpr uint16_t kDisabledDeltaLineSkip = 0xfffd;
constexpr uint16_t kDisabledDeltaFirstPacket = 0x1352;

struct Header
{
    uint16_t frame_count{};
    uint16_t width{};
    uint16_t height{};
    uint16_t bits_per_pixel{};
    int16_t flags{};
    uint32_t speed{};
    uint16_t unused{};
    int32_t create_time{};
    int32_t create_user{};
    int32_t update_time{};
    int32_t update_user{};
    uint16_t aspect_x{};
    uint16_t aspect_y{};
    int64_t declared_size_adjustment{};
};

enum class FieldType
{
    U8,
    U16,
    I16,
    U32,
    I32,
};

struct FieldSpec
{
    std::string name;
    FieldType type{};
    size_t offset{};
    size_t count{};
};

struct PathRecord
{
    int16_t scroller_top{};
    std::vector<std::string> path_segments;
    std::vector<std::string> wildcard_segments;
};

struct SettingsPrefix
{
    std::array<PathRecord, 18> paths;
    std::array<uint8_t, 866> settings{};
    std::array<std::array<uint8_t, 3>, 6> menu_colors{};
    std::array<uint8_t, 100> ink_strengths{};
};

struct CelPrefix
{
    int16_t center_x{};
    int16_t center_y{};
    int16_t stretch_x{};
    int16_t stretch_y{};
    int16_t rotation_x{};
    int16_t rotation_y{};
    int16_t rotation_z{};
    int16_t current_frame{};
    int32_t next_frame_offset{};
    int16_t transparent_color{};
};

struct Prefix
{
    bool settings_kind{};
    SettingsPrefix settings;
    CelPrefix cel;
};

struct Image
{
    uint16_t width{};
    uint16_t height{};
    std::array<std::array<uint8_t, 3>, 256> palette{};
    std::vector<uint8_t> pixels;
};

struct PcmFormat
{
    uint16_t format_tag{};
    uint16_t channels{};
    uint32_t samples_per_second{};
    uint32_t average_bytes_per_second{};
    uint16_t block_alignment{};
    uint16_t bits_per_sample{};
    uint32_t length_marker{};
};

enum class FrameMode
{
    Normal,
    Ring,
    Empty,
    Disabled,
};

enum class ChunkKind
{
    Postage,
    Palette,
    ByteRun,
    Delta,
    Copy,
    Custom,
    CountedCustom,
    AudioFormat,
    InitialAudio,
    Audio,
    AudioStop,
    DisabledData,
    RedundantDeltaData,
};

struct ChunkPlan
{
    ChunkKind kind{};
    uint32_t audio_size{};
    std::optional<uint8_t> alignment_padding;
};

struct Frame
{
    FrameMode mode{ FrameMode::Normal };
    std::string bitmap_name;
    std::vector<ChunkPlan> chunks;
    std::array<uint16_t, 8> custom_area{};
    Image image;
};

enum class ExceptionalFrameKind
{
    Disabled,
    RedundantDelta,
};

struct ExceptionalFrame
{
    uint16_t number{};
    ExceptionalFrameKind kind{};
};

struct PaddingOverride
{
    uint16_t frame_number{};
    ChunkKind chunk_kind{};
    uint8_t value{};
};

struct CustomAreaOverride
{
    uint16_t frame_number{};
    std::array<uint16_t, 4> area{};
};

struct VideoOverride
{
    uint16_t frame_number{};
    ChunkKind kind{};
};

struct EncodingMetadata
{
    bool custom_codec{};
    bool implicit_black_first{};
    std::vector<PaddingOverride> padding;
    std::vector<ExceptionalFrame> exceptional_frames;
    std::vector<CustomAreaOverride> custom_areas;
    std::vector<VideoOverride> video_overrides;
};

struct Animation
{
    std::string output_name;
    Header header;
    Prefix prefix;
    std::optional<PcmFormat> audio_format;
    std::optional<uint32_t> audio_block_size_override;
    std::string video_path;
    std::optional<std::string> audio_path;
    std::vector<uint8_t> audio;
    std::vector<Frame> frames;
    EncodingMetadata encoding;
};

uint16_t read_u16(const std::vector<uint8_t> &data, size_t offset)
{
    if(offset > data.size() || data.size() - offset < 2)
        throw std::runtime_error("unexpected end of animation");
    return static_cast<uint16_t>(data[offset] | static_cast<uint16_t>(data[offset + 1]) << 8);
}


int16_t read_i16(const std::vector<uint8_t> &data, size_t offset)
{
    return static_cast<int16_t>(read_u16(data, offset));
}


uint32_t read_u32(const std::vector<uint8_t> &data, size_t offset)
{
    if(offset > data.size() || data.size() - offset < 4)
        throw std::runtime_error("unexpected end of animation");
    return static_cast<uint32_t>(data[offset]) | static_cast<uint32_t>(data[offset + 1]) << 8 | static_cast<uint32_t>(data[offset + 2]) << 16 | static_cast<uint32_t>(data[offset + 3]) << 24;
}


int32_t read_i32(const std::vector<uint8_t> &data, size_t offset)
{
    return static_cast<int32_t>(read_u32(data, offset));
}


void append_u16(std::vector<uint8_t> &data, uint16_t value)
{
    data.push_back(static_cast<uint8_t>(value));
    data.push_back(static_cast<uint8_t>(value >> 8));
}


void append_u32(std::vector<uint8_t> &data, uint32_t value)
{
    data.push_back(static_cast<uint8_t>(value));
    data.push_back(static_cast<uint8_t>(value >> 8));
    data.push_back(static_cast<uint8_t>(value >> 16));
    data.push_back(static_cast<uint8_t>(value >> 24));
}


void store_u16(std::vector<uint8_t> &data, size_t offset, uint16_t value)
{
    if(offset > data.size() || data.size() - offset < 2)
        throw std::runtime_error("internal write bounds error");
    data[offset] = static_cast<uint8_t>(value);
    data[offset + 1] = static_cast<uint8_t>(value >> 8);
}


void store_u32(std::vector<uint8_t> &data, size_t offset, uint32_t value)
{
    if(offset > data.size() || data.size() - offset < 4)
        throw std::runtime_error("internal write bounds error");
    data[offset] = static_cast<uint8_t>(value);
    data[offset + 1] = static_cast<uint8_t>(value >> 8);
    data[offset + 2] = static_cast<uint8_t>(value >> 16);
    data[offset + 3] = static_cast<uint8_t>(value >> 24);
}


void repair_disabled_delta_controls(std::vector<uint8_t> &chunk)
{
    if(chunk.size() < 14 || read_u16(chunk, 6) != 151 || read_u16(chunk, 8) != 0 || read_u16(chunk, 10) != 1 || read_u16(chunk, 12) != 0)
        throw std::runtime_error("unsupported disabled-frame control-word pattern");
    store_u16(chunk, 8, kDisabledDeltaLineSkip);
    store_u16(chunk, 12, kDisabledDeltaFirstPacket);
}


void disable_delta_controls(std::vector<uint8_t> &chunk)
{
    if(chunk.size() < 14 || read_u16(chunk, 6) != 151 || read_u16(chunk, 8) != kDisabledDeltaLineSkip || read_u16(chunk, 10) != 1 || read_u16(chunk, 12) != kDisabledDeltaFirstPacket)
        throw std::runtime_error("disabled frame BMP does not produce the required SS2 control-word pattern");
    std::fill_n(chunk.begin(), 6, 0);
    store_u16(chunk, 8, 0);
    store_u16(chunk, 12, 0);
}


std::vector<uint8_t> read_file(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if(!stream)
        throw std::runtime_error("could not open file: " + path.string());
    const std::streampos end = stream.tellg();
    if(end < 0 || static_cast<uint64_t>(end) > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("file exceeds the animation format limit: " + path.string());
    std::vector<uint8_t> result(static_cast<size_t>(end));
    stream.seekg(0);
    if(!result.empty())
        stream.read(reinterpret_cast<char *>(result.data()), static_cast<std::streamsize>(result.size()));
    if(!stream)
        throw std::runtime_error("could not read file: " + path.string());
    return result;
}


std::filesystem::path resolve_input_path(const std::filesystem::path &requested, std::string_view description)
{
    std::filesystem::path resolved;
    if(!freegag::resolve_existing_host_path_case_insensitive(requested, &resolved) || !std::filesystem::is_regular_file(resolved))
        throw std::runtime_error("could not open " + std::string(description) + ": " + requested.string());
    return resolved;
}


bool exists_case_insensitive(const std::filesystem::path &path)
{
    std::filesystem::path resolved;
    return freegag::resolve_existing_host_path_case_insensitive(path, &resolved);
}


bool ends_with_ascii_case_insensitive(std::string_view text, std::string_view suffix)
{
    if(text.size() < suffix.size())
        return false;
    return std::equal(suffix.rbegin(), suffix.rend(), text.rbegin(), [](unsigned char left, unsigned char right) { return std::tolower(left) == std::tolower(right); });
}


void validate_flat_name(std::string_view name, std::string_view description)
{
    if(name.empty() || name == "." || name == ".." || name.size() > 255 || name.back() == ' ' || name.back() == '.')
        throw std::runtime_error("unsafe " + std::string(description) + ": " + std::string(name));
    for(unsigned char character : name)
        if(character < 0x20 || character == 0x7f || std::string_view("<>:\"/\\|?*").find(static_cast<char>(character)) != std::string_view::npos)
            throw std::runtime_error("unsafe " + std::string(description) + ": " + std::string(name));
}


void validate_component_path(std::string_view text, std::string_view description)
{
    if(text.empty() || text.find('\0') != std::string_view::npos)
        throw std::runtime_error("invalid " + std::string(description) + ": " + std::string(text));
    const std::filesystem::path path = freegag::normalize_host_path(std::filesystem::path(text));
    const std::filesystem::path filename = path.filename();
    if(filename.empty() || filename == "." || filename == "..")
        throw std::runtime_error("invalid " + std::string(description) + ": " + std::string(text));
}


std::vector<FieldSpec> settings_fields()
{
    std::vector<FieldSpec> result;
    size_t offset = 0;
    auto add = [&](std::string name, FieldType type, size_t count = 1)
    {
        const size_t width = type == FieldType::U8 ? 1 : (type == FieldType::U16 || type == FieldType::I16 ? 2 : 4);
        result.push_back({ std::move(name), type, offset, count });
        offset += width * count;
    };
    add("id.size", FieldType::U32);
    add("id.type", FieldType::U16);
    add("id.version", FieldType::U16);
    add("frame_index", FieldType::I16);
    add("current_color", FieldType::I16);
    add("zoom_scale", FieldType::I16);
    for(std::string name : { "zoom_open", "use_brush", "display_coordinates", "fill_polygons", "outline_polygons", "closed_curve", "multi_frame", "clear_moveout", "zero_transparent", "render_under",
            "render_one_color", "fit_colors", "make_mask", "use_mask", "palette_fit", "file_type" })
        add(std::move(name), FieldType::U8);
    add("quick_palette", FieldType::U8, 8);
    add("ink_id", FieldType::I16);
    add("ink_slots", FieldType::U8, 8);
    add("pen_tool_id", FieldType::I16);
    add("pen_tool_slots", FieldType::U8, 8);
    for(std::string name : { "fli_center_x", "fli_center_y", "quick_center_x", "quick_center_y", "zoom_center_x", "zoom_center_y", "zoom_window_center_x", "zoom_window_center_y", "zoom_window_width",
            "zoom_window_height", "tint_percent", "text_window_width", "text_window_height", "text_window_x", "text_window_y", "text_y_offset" })
        add(std::move(name), FieldType::I16);
    add("text_cursor_position", FieldType::I32);
    for(std::string name : { "top_tool", "top_ink", "star_points", "star_ratio", "grid_x", "grid_y", "grid_width", "grid_height" })
        add(std::move(name), FieldType::I16);
    add("use_grid", FieldType::U8);
    add("dither_threshold", FieldType::U8);
    for(std::string name :
        { "air_speed", "air_spread", "quantize_x", "quantize_y", "radial_center_x", "radial_center_y", "radial_radius", "marked_x", "marked_y", "transition_frames", "segment_start", "segment_stop" })
        add(std::move(name), FieldType::I16);
    add("browse_action", FieldType::U8);
    add("separate_rgb", FieldType::U8);
    add("separate_threshold", FieldType::I16);
    for(std::string name : { "optics_tween", "optics_ease", "optics_ease_out", "optics_pong", "optics_reverse", "optics_complete", "optics_source", "optics_outline", "optics_mode", "optics_spin",
            "optics_size", "optics_path", "optics_mouse", "optics_size_mouse" })
        add(std::move(name), FieldType::U8);
    add("optics_turn", FieldType::I16);
    add("optics_transform.next_link", FieldType::U32);
    for(std::string group : { "spin_center", "spin_axis", "spin_theta" })
        for(char axis : std::string("xyz"))
            add("optics_transform." + group + "." + axis, FieldType::I16);
    add("optics_transform.theta_start", FieldType::I16);
    add("optics_transform.theta_end", FieldType::I16);
    for(char axis : std::string("xyz"))
        add("optics_transform.size_center." + std::string(1, axis), FieldType::I16);
    for(std::string name : { "x_numerator", "x_denominator", "y_numerator", "y_denominator", "both_numerator", "both_denominator" })
        add("optics_transform." + name, FieldType::I16);
    for(char axis : std::string("xyz"))
        add("optics_transform.move." + std::string(1, axis), FieldType::I16);
    for(std::string name : { "spline_tension", "spline_continuity", "spline_bias", "time_mode", "separate_box" })
        add(std::move(name), FieldType::I16);
    add("time_marks", FieldType::I16, 4);
    add("range_starts", FieldType::I16, 4);
    add("range_stops", FieldType::I16, 4);
    add("brush_frame_index", FieldType::I16);
    add("palette_target", FieldType::I16);
    add("hls_mode", FieldType::U8);
    add("bundle_index", FieldType::U8);
    for(size_t bundle = 0; bundle < 2; ++bundle)
    {
        add("bundle" + std::to_string(bundle) + ".count", FieldType::I16);
        add("bundle" + std::to_string(bundle) + ".colors", FieldType::U8, 256);
    }
    for(std::string name : { "color_closeness", "color_tint", "cycle_draw_index" })
        add(std::move(name), FieldType::I16);
    for(std::string name : { "cycle_draw", "title_justify", "title_scroll", "title_move" })
        add(std::move(name), FieldType::U8);
    for(std::string name : { "path_tension", "path_continuity", "path_bias", "path_closed", "color_blend", "font_height", "box_bevel", "redo.type" })
        add(std::move(name), FieldType::I16);
    add("redo.parameter_words", FieldType::U16, 7);
    add("font_type", FieldType::I16);
    add("editor_y_offset", FieldType::I16);
    add("editor_cursor_position", FieldType::I32);
    add("cel_tool", FieldType::I16);
    for(std::string name : { "paste_increment_cel", "cel_blue_last", "cel_move_to_cursor", "cel_stream_draw" })
        add(std::move(name), FieldType::U8);
    add("rotation_grid", FieldType::U16);
    for(std::string name : { "tween_end", "tween_tool", "tween_magnet" })
        add(std::move(name), FieldType::I16);
    add("tween_spline", FieldType::U8);
    add("pen_brush_type", FieldType::U8);
    for(std::string name : { "circle_brush_size", "square_brush_size", "line_brush_size", "line_brush_angle", "gel_brush_size" })
        add(std::move(name), FieldType::I16);
    add("random_seed", FieldType::U32);
    for(std::string name : { "composite_type", "composite_still", "composite_color_fit", "composite_reverse", "composite_match_size", "composite_b_first" })
        add(std::move(name), FieldType::U8);
    for(std::string name : { "composite_overlap_frames", "composite_venetian_height", "composite_louver_width", "composite_box_height", "composite_box_width", "expand_x", "expand_y", "font_spacing",
            "font_leading", "font_unzag" })
        add(std::move(name), FieldType::I16);
    if(offset != 866)
        throw std::runtime_error("internal settings schema size mismatch");
    return result;
}


size_t field_width(FieldType type)
{
    if(type == FieldType::U8)
        return 1;
    if(type == FieldType::U16 || type == FieldType::I16)
        return 2;
    return 4;
}


std::string_view field_type_name(FieldType type)
{
    switch(type)
    {
    case FieldType::U8:
        return "u8";
    case FieldType::U16:
        return "u16";
    case FieldType::I16:
        return "i16";
    case FieldType::U32:
        return "u32";
    case FieldType::I32:
        return "i32";
    }
    throw std::runtime_error("invalid settings field type");
}


std::vector<std::string> fixed_string_segments(const uint8_t *data, size_t size)
{
    size_t used = size;
    while(used != 0 && data[used - 1] == 0)
        --used;
    std::vector<std::string> result;
    size_t start = 0;
    while(start < used)
    {
        size_t end = start;
        while(end < used && data[end] != 0)
        {
            if(data[end] < 0x20 || data[end] > 0x7e)
                throw std::runtime_error("prefix path contains non-printable data");
            ++end;
        }
        result.emplace_back(reinterpret_cast<const char *>(data + start), end - start);
        start = end + 1;
    }
    return result;
}


void store_fixed_segments(uint8_t *destination, size_t size, const std::vector<std::string> &segments)
{
    std::fill(destination, destination + size, 0);
    size_t position = 0;
    for(size_t index = 0; index < segments.size(); ++index)
    {
        const std::string &segment = segments[index];
        for(unsigned char character : segment)
            if(character < 0x20 || character > 0x7e)
                throw std::runtime_error("prefix path segment contains non-printable data");
        const size_t required = segment.size() + (index + 1 < segments.size() ? 1 : 0);
        if(required > size - position)
            throw std::runtime_error("prefix path segments exceed their fixed field");
        std::copy(segment.begin(), segment.end(), destination + position);
        position += segment.size();
        if(index + 1 < segments.size())
            ++position;
    }
}


void require_range(size_t offset, size_t size, size_t end, std::string_view description)
{
    if(offset > end || size > end - offset)
        throw std::runtime_error("invalid " + std::string(description) + " bounds");
}


Header decode_header(const std::vector<uint8_t> &data)
{
    if(data.size() < kHeaderSize)
        throw std::runtime_error("truncated FLC header");
    if(read_u16(data, 4) != kFlicSignature)
        throw std::runtime_error("only 0xAF12 FLC animations are supported");
    Header result;
    result.frame_count = read_u16(data, 6);
    result.width = read_u16(data, 8);
    result.height = read_u16(data, 10);
    result.bits_per_pixel = read_u16(data, 12);
    result.flags = read_i16(data, 14);
    result.speed = read_u32(data, 16);
    result.unused = read_u16(data, 20);
    result.create_time = read_i32(data, 22);
    result.create_user = read_i32(data, 26);
    result.update_time = read_i32(data, 30);
    result.update_user = read_i32(data, 34);
    result.aspect_x = read_u16(data, 38);
    result.aspect_y = read_u16(data, 40);
    result.declared_size_adjustment = static_cast<int64_t>(data.size()) - read_u32(data, 0);
    if(result.width == 0 || result.height == 0 || result.bits_per_pixel != 8)
        throw std::runtime_error("only nonempty 8-bit indexed animations are supported");
    const uint64_t pixel_count = static_cast<uint64_t>(result.width) * result.height;
    if(pixel_count > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("animation dimensions overflow");
    if(std::any_of(data.begin() + 42, data.begin() + 80, [](uint8_t value) { return value != 0; }) || std::any_of(data.begin() + 88, data.begin() + 128, [](uint8_t value) { return value != 0; }))
        throw std::runtime_error("FLC header contains unrecognized nonzero padding");
    return result;
}


Prefix decode_prefix(const std::vector<uint8_t> &data, size_t *frame_offset)
{
    const size_t offset = kHeaderSize;
    const uint32_t size = read_u32(data, offset);
    if(read_u16(data, offset + 4) != kPrefixSignature || size < 14)
        throw std::runtime_error("animation has no supported Animator prefix");
    require_range(offset, size, data.size(), "prefix");
    if(read_u32(data, 80) != offset + size)
        throw std::runtime_error("first-frame offset does not match the prefix");
    Prefix result;
    const size_t chunk = offset + 6;
    const uint32_t chunk_size = read_u32(data, chunk);
    const uint16_t chunk_type = read_u16(data, chunk + 4);
    const uint16_t chunk_version = read_u16(data, chunk + 6);
    if(chunk_size != size - 6 || chunk_version != 0)
        throw std::runtime_error("unsupported Animator prefix wrapper");
    if(chunk_type == 2 && size == 2778)
    {
        result.settings_kind = true;
        size_t position = chunk + 8;
        if(read_u32(data, position) != 1772 || read_u16(data, position + 4) != 2 || read_u16(data, position + 6) != 0)
            throw std::runtime_error("invalid Animator path settings chunk");
        position += 8;
        for(PathRecord &path : result.settings.paths)
        {
            path.scroller_top = read_i16(data, position);
            path.path_segments = fixed_string_segments(data.data() + position + 2, 80);
            path.wildcard_segments = fixed_string_segments(data.data() + position + 82, 16);
            position += 98;
        }
        if(read_u32(data, position) != 866 || read_u16(data, position + 4) != 3 || read_u16(data, position + 6) != 10)
            throw std::runtime_error("invalid Animator version-10 settings chunk");
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(position), result.settings.settings.size(), result.settings.settings.begin());
        position += result.settings.settings.size();
        if(read_u32(data, position) != 126 || read_u16(data, position + 4) != 5 || read_u16(data, position + 6) != 0)
            throw std::runtime_error("invalid Animator slow-settings chunk");
        position += 8;
        for(auto &color : result.settings.menu_colors)
        {
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(position), 3, color.begin());
            position += 3;
        }
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(position), result.settings.ink_strengths.size(), result.settings.ink_strengths.begin());
        position += result.settings.ink_strengths.size();
        if(position != offset + size)
            throw std::runtime_error("invalid Animator settings prefix size");
    }
    else if(chunk_type == 3 && size == 72 && chunk_size == 66)
    {
        result.settings_kind = false;
        result.cel.center_x = read_i16(data, chunk + 8);
        result.cel.center_y = read_i16(data, chunk + 10);
        result.cel.stretch_x = read_i16(data, chunk + 12);
        result.cel.stretch_y = read_i16(data, chunk + 14);
        result.cel.rotation_x = read_i16(data, chunk + 16);
        result.cel.rotation_y = read_i16(data, chunk + 18);
        result.cel.rotation_z = read_i16(data, chunk + 20);
        result.cel.current_frame = read_i16(data, chunk + 22);
        result.cel.next_frame_offset = read_i32(data, chunk + 24);
        result.cel.transparent_color = read_i16(data, chunk + 28);
        if(std::any_of(data.begin() + static_cast<std::ptrdiff_t>(chunk + 30), data.begin() + static_cast<std::ptrdiff_t>(chunk + 66), [](uint8_t value) { return value != 0; }))
            throw std::runtime_error("CEL prefix contains nonzero reserved data");
    }
    else
    {
        throw std::runtime_error("unsupported Animator prefix layout");
    }
    *frame_offset = offset + size;
    return result;
}


std::optional<uint8_t> trailing_padding(const std::vector<uint8_t> &data, size_t position, size_t end, std::string_view description)
{
    if(position == end)
        return std::nullopt;
    if(position + 1 == end)
        return data[position];
    throw std::runtime_error(std::string(description) + " has unexpected trailing data");
}


std::optional<uint8_t> decode_palette(const std::vector<uint8_t> &data, size_t begin, size_t end, Image &image)
{
    require_range(begin, 2, end, "palette packet count");
    uint32_t packet_count = read_u16(data, begin);
    begin += 2;
    uint32_t color = 0;
    for(uint32_t packet = 0; packet < packet_count; ++packet)
    {
        require_range(begin, 2, end, "palette packet");
        color += data[begin++];
        uint32_t count = data[begin++];
        if(count == 0)
            count = 256;
        if(color > 256 || count > 256 - color)
            throw std::runtime_error("palette packet exceeds 256 colors");
        require_range(begin, count * 3, end, "palette colors");
        for(uint32_t index = 0; index < count; ++index)
        {
            image.palette[color][0] = data[begin++];
            image.palette[color][1] = data[begin++];
            image.palette[color][2] = data[begin++];
            ++color;
        }
    }
    return trailing_padding(data, begin, end, "palette chunk");
}


std::optional<uint8_t> decode_byte_run(const std::vector<uint8_t> &data, size_t begin, size_t end, Image &image)
{
    for(uint32_t y = 0; y < image.height; ++y)
    {
        require_range(begin, 1, end, "byte-run line");
        ++begin;
        uint32_t x = 0;
        while(x < image.width)
        {
            require_range(begin, 1, end, "byte-run packet");
            const int8_t encoded = static_cast<int8_t>(data[begin++]);
            if(encoded == 0)
                throw std::runtime_error("zero-length byte-run packet");
            if(encoded < 0)
            {
                const uint32_t count = static_cast<uint32_t>(-encoded);
                require_range(begin, count, end, "byte-run literal");
                if(count > image.width - x)
                    throw std::runtime_error("byte-run line overflows");
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(begin), count, image.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y) * image.width + x));
                begin += count;
                x += count;
            }
            else
            {
                const uint32_t count = static_cast<uint8_t>(encoded);
                require_range(begin, 1, end, "byte-run value");
                if(count > image.width - x)
                    throw std::runtime_error("byte-run line overflows");
                std::fill_n(image.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y) * image.width + x), count, data[begin++]);
                x += count;
            }
        }
    }
    return trailing_padding(data, begin, end, "byte-run chunk");
}


std::optional<uint8_t> decode_delta(const std::vector<uint8_t> &data, size_t begin, size_t end, Image &image)
{
    require_range(begin, 2, end, "SS2 line count");
    uint32_t remaining = read_u16(data, begin);
    begin += 2;
    uint32_t y = 0;
    while(remaining != 0)
    {
        require_range(begin, 2, end, "SS2 line control");
        int16_t control = read_i16(data, begin);
        while(control < 0 && (static_cast<uint16_t>(control) & 0x4000) != 0)
        {
            y += static_cast<uint32_t>(-static_cast<int32_t>(control));
            begin += 2;
            if(y >= image.height)
                throw std::runtime_error("SS2 line skip exceeds the image");
            require_range(begin, 2, end, "SS2 line control");
            control = read_i16(data, begin);
        }
        if(y >= image.height)
            throw std::runtime_error("SS2 writes beyond the image");
        if(control < 0)
        {
            image.pixels[static_cast<size_t>(y) * image.width + image.width - 1] = static_cast<uint8_t>(control);
            begin += 2;
            require_range(begin, 2, end, "SS2 packet count");
            control = read_i16(data, begin);
        }
        if(control < 0)
            throw std::runtime_error("invalid SS2 packet count");
        begin += 2;
        uint32_t x = 0;
        for(int32_t packet = 0; packet < control; ++packet)
        {
            require_range(begin, 2, end, "SS2 packet");
            x += data[begin++];
            const int8_t count = static_cast<int8_t>(data[begin++]);
            if(count >= 0)
            {
                const uint32_t bytes = static_cast<uint32_t>(count) * 2;
                require_range(begin, bytes, end, "SS2 literal");
                if(x > image.width || bytes > image.width - x)
                    throw std::runtime_error("SS2 line overflows at row " + std::to_string(y) + ", column " + std::to_string(x) + ", count " + std::to_string(bytes));
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(begin), bytes, image.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(y) * image.width + x));
                begin += bytes;
                x += bytes;
            }
            else
            {
                const uint32_t pairs = static_cast<uint32_t>(-count);
                require_range(begin, 2, end, "SS2 run");
                if(x > image.width || pairs * 2 > image.width - x)
                    throw std::runtime_error("SS2 line overflows at row " + std::to_string(y) + ", column " + std::to_string(x) + ", count " + std::to_string(pairs * 2));
                for(uint32_t pair = 0; pair < pairs; ++pair)
                {
                    image.pixels[static_cast<size_t>(y) * image.width + x++] = data[begin];
                    image.pixels[static_cast<size_t>(y) * image.width + x++] = data[begin + 1];
                }
                begin += 2;
            }
        }
        ++y;
        --remaining;
    }
    return trailing_padding(data, begin, end, "SS2 chunk");
}


void decode_custom(const std::vector<uint8_t> &data, size_t begin, size_t end, Image &image, bool packet_counted, std::array<uint16_t, 8> *area)
{
    require_range(begin, 16, end, "custom frame header");
    for(size_t index = 0; index < area->size(); ++index)
        (*area)[index] = read_u16(data, begin + index * 2);
    const uint32_t width = (*area)[0];
    const uint32_t height = (*area)[1];
    const uint32_t left = (*area)[2];
    const uint32_t top = (*area)[3];
    if(width == 0 || height == 0 || left > image.width || top > image.height || width > image.width - left || height > image.height - top)
        throw std::runtime_error("custom frame rectangle exceeds the image");
    begin += 16;
    for(uint32_t y = 0; y < height; ++y)
    {
        uint32_t packet_count = 0;
        if(packet_counted)
        {
            require_range(begin, 2, end, "custom line packet count");
            packet_count = read_u16(data, begin);
            begin += 2;
            if(packet_count == 0)
                continue;
        }
        uint32_t x = 0;
        do
        {
            if(packet_counted)
            {
                require_range(begin, 1, end, "custom packet skip");
                x += data[begin++];
                --packet_count;
            }
            require_range(begin, 1, end, "custom packet control");
            const uint8_t control_byte = data[begin++];
            const uint8_t type = control_byte >> 6;
            const uint32_t control = control_byte & 0x3f;
            uint32_t count = 0;
            if(type == 0)
            {
                count = control;
                require_range(begin, 1, end, "custom run");
                if((count == 0 && !packet_counted) || x > width || count > width - x)
                    throw std::runtime_error("invalid custom run length");
                std::fill_n(image.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(top + y) * image.width + left + x), count, data[begin++]);
            }
            else if(type == 1)
            {
                count = control;
                require_range(begin, count, end, "custom literal");
                if((count == 0 && !packet_counted) || x > width || count > width - x)
                    throw std::runtime_error("invalid custom literal length");
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(begin), count, image.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(top + y) * image.width + left + x));
                begin += count;
            }
            else
            {
                uint32_t source_x = 0;
                uint32_t source_y = 0;
                if(type == 2)
                {
                    require_range(begin, 1, end, "custom short reference");
                    const uint32_t value = control << 8 | data[begin++];
                    count = 3;
                    source_x = value & 0x1ff;
                    const uint32_t back = value >> 9 & 0x1f;
                    if(back > y)
                        throw std::runtime_error("custom short reference precedes the image");
                    source_y = y - back;
                }
                else
                {
                    require_range(begin, 2, end, "custom long reference");
                    const uint32_t value = control << 16 | static_cast<uint32_t>(data[begin]) << 8 | data[begin + 1];
                    begin += 2;
                    count = value & 0x1f;
                    source_x = value >> 5 & 0x3ff;
                    const uint32_t back = value >> 15 & 0x7f;
                    if(back > y)
                        throw std::runtime_error("custom long reference precedes the image");
                    source_y = y - back;
                }
                if((count == 0 && !packet_counted) || source_x > width || count > width - source_x || x > width || count > width - x)
                    throw std::runtime_error("custom reference exceeds its rectangle");
                for(uint32_t index = 0; index < count; ++index)
                    image.pixels[static_cast<size_t>(top + y) * image.width + left + x + index] = image.pixels[static_cast<size_t>(top + source_y) * image.width + left + source_x + index];
            }
            x += count;
        } while(packet_counted ? packet_count != 0 : x < width);
        if(!packet_counted && x != width)
            throw std::runtime_error("custom frame line has the wrong width");
    }
    if(begin != end)
        throw std::runtime_error("custom frame chunk has unexpected trailing data");
}


ChunkKind chunk_kind(uint16_t type)
{
    switch(type)
    {
    case kPostageStampChunk:
        return ChunkKind::Postage;
    case kPaletteChunk:
        return ChunkKind::Palette;
    case kByteRunChunk:
        return ChunkKind::ByteRun;
    case kDeltaChunk:
        return ChunkKind::Delta;
    case kCopyChunk:
        return ChunkKind::Copy;
    case kCustomChunk:
        return ChunkKind::Custom;
    case kCountedCustomChunk:
        return ChunkKind::CountedCustom;
    case kAudioFormatChunk:
        return ChunkKind::AudioFormat;
    case kInitialAudioChunk:
        return ChunkKind::InitialAudio;
    case kAudioChunk:
        return ChunkKind::Audio;
    case kStopAudioChunk:
        return ChunkKind::AudioStop;
    default:
        throw std::runtime_error("unsupported FLC chunk type " + std::to_string(type));
    }
}


std::optional<uint8_t> validate_postage_stamp(const std::vector<uint8_t> &data, size_t offset, size_t end)
{
    require_range(offset, 18, end, "postage-stamp header");
    const uint16_t height = read_u16(data, offset + 6);
    const uint16_t width = read_u16(data, offset + 8);
    const uint16_t translation = read_u16(data, offset + 10);
    const uint32_t nested_size = read_u32(data, offset + 12);
    const uint16_t nested_type = read_u16(data, offset + 16);
    if(width == 0 || width > 100 || height == 0 || height > 63 || translation != 1 || nested_size != end - (offset + 12)
        || (nested_type != kByteRunChunk && nested_type != kCopyChunk && nested_type != kPostageStampChunk))
        throw std::runtime_error("invalid postage-stamp chunk");
    if(nested_type == kPostageStampChunk)
        return trailing_padding(data, offset + 18 + 256, end, "postage-stamp translation table");
    if(nested_type == kCopyChunk)
        return trailing_padding(data, offset + 18 + static_cast<size_t>(width) * height, end, "postage-stamp literal");
    Image stamp;
    stamp.width = width;
    stamp.height = height;
    stamp.pixels.resize(static_cast<size_t>(width) * height);
    return decode_byte_run(data, offset + 18, end, stamp);
}


bool pcm_formats_equal(const PcmFormat &left, const PcmFormat &right);


std::string make_bitmap_name(std::string_view component_base, size_t frame_number);


PcmFormat decode_audio_format(const std::vector<uint8_t> &data, size_t begin, size_t end)
{
    static constexpr std::array<uint8_t, 8> signature{ 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' };
    if(end - begin != 28 || !std::equal(signature.begin(), signature.end(), data.begin() + static_cast<std::ptrdiff_t>(begin)))
        throw std::runtime_error("invalid animation PCM format chunk");
    PcmFormat result;
    result.length_marker = read_u32(data, begin + 8);
    result.format_tag = read_u16(data, begin + 12);
    result.channels = read_u16(data, begin + 14);
    result.samples_per_second = read_u32(data, begin + 16);
    result.average_bytes_per_second = read_u32(data, begin + 20);
    result.block_alignment = read_u16(data, begin + 24);
    result.bits_per_sample = read_u16(data, begin + 26);
    if((result.length_marker != 16 && result.length_marker != 18) || result.format_tag != 1 || result.channels == 0 || result.samples_per_second == 0 || result.block_alignment == 0
        || (result.bits_per_sample != 8 && result.bits_per_sample != 16) || result.average_bytes_per_second != result.samples_per_second * result.block_alignment
        || result.block_alignment != result.channels * (result.bits_per_sample / 8))
        throw std::runtime_error("unsupported animation PCM format");
    return result;
}


Animation decode_animation(const std::vector<uint8_t> &data, std::string output_name)
{
    Animation result;
    result.output_name = std::move(output_name);
    const std::string component_base = std::filesystem::path(result.output_name).stem().string();
    validate_flat_name(component_base, "component basename");
    result.video_path = component_base;
    result.header = decode_header(data);
    size_t position = 0;
    result.prefix = decode_prefix(data, &position);
    Image active;
    active.width = result.header.width;
    active.height = result.header.height;
    active.pixels.resize(static_cast<size_t>(active.width) * active.height);
    uint32_t physical_frame = 0;
    while(position < data.size())
    {
        require_range(position, 16, data.size(), "frame header");
        const uint32_t frame_size = read_u32(data, position);
        const uint16_t signature = read_u16(data, position + 4);
        const uint16_t chunk_count = read_u16(data, position + 6);
        if(signature != kFrameSignature || frame_size < 16)
            throw std::runtime_error("invalid FLC frame header");
        require_range(position, frame_size, data.size(), "frame");
        if(std::any_of(data.begin() + static_cast<std::ptrdiff_t>(position + 8), data.begin() + static_cast<std::ptrdiff_t>(position + 16), [](uint8_t value) { return value != 0; }))
            throw std::runtime_error("FLC frame contains nonzero reserved data");
        if(physical_frame == 0 && read_u32(data, 84) != position + frame_size)
            throw std::runtime_error("second-frame offset does not match the first frame");
        Frame frame;
        Image decoded = active;
        bool disabled = false;
        size_t chunk_position = position + 16;
        const size_t frame_end = position + frame_size;
        for(uint32_t chunk_index = 0; chunk_index < chunk_count; ++chunk_index)
        {
            require_range(chunk_position, 6, frame_end, "chunk header");
            const uint32_t stored_size = read_u32(data, chunk_position);
            const uint16_t type = read_u16(data, chunk_position + 4);
            if(stored_size == 0 && type == 0)
            {
                if(chunk_count != 1 || chunk_index != 0 || disabled)
                    throw std::runtime_error("invalid disabled-frame layout");
                std::vector<uint8_t> repaired(data.begin() + static_cast<std::ptrdiff_t>(chunk_position), data.begin() + static_cast<std::ptrdiff_t>(frame_end));
                if(result.header.width == 220 && result.header.height == 156 && repaired.size() == 30716 && read_u16(repaired, 6) == 151 && read_u16(repaired, 8) == 0 && read_u16(repaired, 10) == 1
                    && read_u16(repaired, 12) == 0)
                    repair_disabled_delta_controls(repaired);
                decode_delta(repaired, 6, repaired.size(), decoded);
                disabled = true;
                frame.chunks.push_back({ ChunkKind::DisabledData, 0 });
                chunk_position = frame_end;
                continue;
            }
            const uint64_t literal_bytes = static_cast<uint64_t>(result.header.width) * result.header.height;
            const uint32_t physical_size = type == kCopyChunk ? static_cast<uint32_t>(literal_bytes + 6) : stored_size;
            if(type == kCopyChunk && stored_size != literal_bytes + 4)
                throw std::runtime_error("unsupported type-16 size-field variant");
            if(physical_size < 6)
                throw std::runtime_error("invalid FLC chunk size");
            require_range(chunk_position, physical_size, frame_end, "chunk");
            const size_t payload = chunk_position + 6;
            const size_t payload_end = chunk_position + physical_size;
            ChunkPlan plan{ chunk_kind(type), 0 };
            switch(type)
            {
            case kPostageStampChunk:
                plan.alignment_padding = validate_postage_stamp(data, chunk_position, payload_end);
                break;
            case kPaletteChunk:
                plan.alignment_padding = decode_palette(data, payload, payload_end, decoded);
                break;
            case kByteRunChunk:
                plan.alignment_padding = decode_byte_run(data, payload, payload_end, decoded);
                break;
            case kDeltaChunk:
            {
                const std::vector<uint8_t> pixels_before = decoded.pixels;
                plan.alignment_padding = decode_delta(data, payload, payload_end, decoded);
                if(decoded.pixels == pixels_before)
                    plan.kind = ChunkKind::RedundantDeltaData;
                break;
            }
            case kCopyChunk:
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(payload), decoded.pixels.size(), decoded.pixels.begin());
                break;
            case kCustomChunk:
                decode_custom(data, payload, payload_end, decoded, false, &frame.custom_area);
                break;
            case kCountedCustomChunk:
                decode_custom(data, payload, payload_end, decoded, true, &frame.custom_area);
                break;
            case kAudioFormatChunk:
            {
                const PcmFormat format = decode_audio_format(data, payload, payload_end);
                if(result.audio_format && !pcm_formats_equal(*result.audio_format, format))
                    throw std::runtime_error("animation changes PCM format midstream");
                result.audio_format = format;
                break;
            }
            case kInitialAudioChunk:
            case kAudioChunk:
                plan.audio_size = static_cast<uint32_t>(payload_end - payload);
                result.audio.insert(result.audio.end(), data.begin() + static_cast<std::ptrdiff_t>(payload), data.begin() + static_cast<std::ptrdiff_t>(payload_end));
                break;
            case kStopAudioChunk:
                if(stored_size != 6)
                    throw std::runtime_error("audio-stop chunk has a payload");
                break;
            default:
                break;
            }
            frame.chunks.push_back(plan);
            chunk_position += physical_size;
        }
        if(chunk_position != frame_end)
            throw std::runtime_error("FLC chunks do not fill their frame");
        frame.image = std::move(decoded);
        frame.mode = disabled ? FrameMode::Disabled : (chunk_count == 0 ? FrameMode::Empty : FrameMode::Normal);
        active = frame.image;
        result.frames.push_back(std::move(frame));
        position = frame_end;
        ++physical_frame;
    }
    if(result.frames.size() != static_cast<size_t>(result.header.frame_count) + 1)
        throw std::runtime_error("physical frame count is not declared frame count plus its ring frame");
    result.frames.back().mode = FrameMode::Ring;
    if(result.audio_format.has_value() != !result.audio.empty())
        throw std::runtime_error("animation PCM format/data chunks are incomplete");
    if(result.audio_format)
        result.audio_path = component_base + ".WAV";
    return result;
}


std::vector<uint8_t> encode_bitmap(const Image &image)
{
    const uint32_t stride = (static_cast<uint32_t>(image.width) + 3) & ~3u;
    const uint64_t pixel_bytes = static_cast<uint64_t>(stride) * image.height;
    const uint64_t total_size = 14 + 40 + 256 * 4 + pixel_bytes;
    if(total_size > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("BMP output is too large");
    std::vector<uint8_t> result;
    result.reserve(static_cast<size_t>(total_size));
    append_u16(result, 0x4d42);
    append_u32(result, static_cast<uint32_t>(total_size));
    append_u16(result, 0);
    append_u16(result, 0);
    append_u32(result, 14 + 40 + 256 * 4);
    append_u32(result, 40);
    append_u32(result, image.width);
    append_u32(result, image.height);
    append_u16(result, 1);
    append_u16(result, 8);
    append_u32(result, 0);
    append_u32(result, static_cast<uint32_t>(pixel_bytes));
    append_u32(result, 0);
    append_u32(result, 0);
    append_u32(result, 256);
    append_u32(result, 256);
    for(const auto &color : image.palette)
    {
        result.push_back(color[2]);
        result.push_back(color[1]);
        result.push_back(color[0]);
        result.push_back(0);
    }
    for(uint32_t row = 0; row < image.height; ++row)
    {
        const size_t source = static_cast<size_t>(image.height - 1 - row) * image.width;
        result.insert(result.end(), image.pixels.begin() + static_cast<std::ptrdiff_t>(source), image.pixels.begin() + static_cast<std::ptrdiff_t>(source + image.width));
        result.insert(result.end(), stride - image.width, 0);
    }
    return result;
}


Image decode_bitmap(const std::vector<uint8_t> &data, uint16_t expected_width, uint16_t expected_height)
{
    if(data.size() < 14 + 40 + 256 * 4 || read_u16(data, 0) != 0x4d42 || read_u32(data, 14) != 40 || read_u16(data, 26) != 1 || read_u16(data, 28) != 8 || read_u32(data, 30) != 0)
        throw std::runtime_error("component is not an uncompressed 8-bit Windows BMP");
    const uint32_t width = read_u32(data, 18);
    const int32_t signed_height = read_i32(data, 22);
    if(width != expected_width || (signed_height != expected_height && signed_height != -static_cast<int32_t>(expected_height)))
        throw std::runtime_error("BMP dimensions do not match the manifest header");
    const uint32_t palette_count = read_u32(data, 46) == 0 ? 256 : read_u32(data, 46);
    const uint32_t pixel_offset = read_u32(data, 10);
    const uint32_t stride = (width + 3) & ~3u;
    if(palette_count != 256 || pixel_offset < 14 + 40 + 256 * 4 || static_cast<uint64_t>(pixel_offset) + static_cast<uint64_t>(stride) * expected_height > data.size())
        throw std::runtime_error("BMP does not contain a complete 256-color image");
    Image result;
    result.width = expected_width;
    result.height = expected_height;
    for(size_t index = 0; index < 256; ++index)
    {
        result.palette[index][0] = data[54 + index * 4 + 2];
        result.palette[index][1] = data[54 + index * 4 + 1];
        result.palette[index][2] = data[54 + index * 4];
    }
    result.pixels.resize(static_cast<size_t>(expected_width) * expected_height);
    for(uint32_t row = 0; row < expected_height; ++row)
    {
        const uint32_t source_row = signed_height > 0 ? expected_height - 1 - row : row;
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(pixel_offset + static_cast<size_t>(source_row) * stride), expected_width,
            result.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row) * expected_width));
    }
    return result;
}


std::vector<uint8_t> encode_wave(const PcmFormat &format, const std::vector<uint8_t> &pcm)
{
    if(format.length_marker != 16 && format.length_marker != 18)
        throw std::runtime_error("unsupported PCM WAV format length");
    const uint64_t riff_size = 20ull + format.length_marker + pcm.size() + (pcm.size() & 1);
    if(riff_size > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("WAV component is too large");
    std::vector<uint8_t> result;
    result.reserve(28 + format.length_marker + pcm.size() + (pcm.size() & 1));
    result.insert(result.end(), { 'R', 'I', 'F', 'F' });
    append_u32(result, static_cast<uint32_t>(riff_size));
    result.insert(result.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    append_u32(result, format.length_marker);
    append_u16(result, format.format_tag);
    append_u16(result, format.channels);
    append_u32(result, format.samples_per_second);
    append_u32(result, format.average_bytes_per_second);
    append_u16(result, format.block_alignment);
    append_u16(result, format.bits_per_sample);
    if(format.length_marker == 18)
        append_u16(result, 0);
    result.insert(result.end(), { 'd', 'a', 't', 'a' });
    append_u32(result, static_cast<uint32_t>(pcm.size()));
    result.insert(result.end(), pcm.begin(), pcm.end());
    if((pcm.size() & 1) != 0)
        result.push_back(0);
    return result;
}


std::pair<PcmFormat, std::vector<uint8_t>> decode_wave(const std::vector<uint8_t> &data)
{
    static constexpr std::array<uint8_t, 4> riff{ 'R', 'I', 'F', 'F' };
    static constexpr std::array<uint8_t, 8> wave_format{ 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' };
    if(data.size() < 44 || !std::equal(riff.begin(), riff.end(), data.begin()) || !std::equal(wave_format.begin(), wave_format.end(), data.begin() + 8) || read_u32(data, 4) != data.size() - 8)
        throw std::runtime_error("invalid WAV component");
    PcmFormat format;
    const uint32_t wave_format_length = read_u32(data, 16);
    format.length_marker = wave_format_length;
    format.format_tag = read_u16(data, 20);
    format.channels = read_u16(data, 22);
    format.samples_per_second = read_u32(data, 24);
    format.average_bytes_per_second = read_u32(data, 28);
    format.block_alignment = read_u16(data, 32);
    format.bits_per_sample = read_u16(data, 34);
    if((wave_format_length != 16 && wave_format_length != 18) || format.format_tag != 1 || format.channels == 0 || format.block_alignment == 0
        || (format.bits_per_sample != 8 && format.bits_per_sample != 16) || format.average_bytes_per_second != format.samples_per_second * format.block_alignment
        || format.block_alignment != format.channels * (format.bits_per_sample / 8))
        throw std::runtime_error("unsupported WAV PCM format");
    static constexpr std::array<uint8_t, 4> data_signature{ 'd', 'a', 't', 'a' };
    const size_t data_header = 20 + wave_format_length;
    if(data_header > data.size() || data.size() - data_header < 8 || !std::equal(data_signature.begin(), data_signature.end(), data.begin() + static_cast<std::ptrdiff_t>(data_header)))
        throw std::runtime_error("WAV component must contain one canonical data chunk");
    if(wave_format_length == 18 && read_u16(data, 36) != 0)
        throw std::runtime_error("extended PCM WAV format data is unsupported");
    const uint32_t pcm_size = read_u32(data, data_header + 4);
    const size_t pcm_begin = data_header + 8;
    if(pcm_size > data.size() - pcm_begin)
        throw std::runtime_error("WAV PCM data is truncated or misaligned");
    const size_t pcm_end = pcm_begin + pcm_size;
    if(data.size() - pcm_end != (pcm_size & 1) || (data.size() != pcm_end && data.back() != 0) || pcm_size % format.block_alignment != 0)
        throw std::runtime_error("WAV PCM data is truncated or misaligned");
    return { format, std::vector<uint8_t>(data.begin() + static_cast<std::ptrdiff_t>(pcm_begin), data.begin() + static_cast<std::ptrdiff_t>(pcm_end)) };
}


std::vector<uint8_t> encode_prefix(const Prefix &prefix)
{
    std::vector<uint8_t> result;
    if(prefix.settings_kind)
    {
        const auto &settings = prefix.settings.settings;
        const uint32_t settings_size =
            static_cast<uint32_t>(settings[0]) | static_cast<uint32_t>(settings[1]) << 8 | static_cast<uint32_t>(settings[2]) << 16 | static_cast<uint32_t>(settings[3]) << 24;
        const uint16_t settings_type = static_cast<uint16_t>(settings[4] | static_cast<uint16_t>(settings[5]) << 8);
        const uint16_t settings_version = static_cast<uint16_t>(settings[6] | static_cast<uint16_t>(settings[7]) << 8);
        if(settings_size != settings.size() || settings_type != 3 || settings_version != 10)
            throw std::runtime_error("settings prefix must retain its version-10 structural header");
        result.resize(2778);
        store_u32(result, 0, 2778);
        store_u16(result, 4, kPrefixSignature);
        store_u32(result, 6, 2772);
        store_u16(result, 10, 2);
        store_u16(result, 12, 0);
        size_t position = 14;
        store_u32(result, position, 1772);
        store_u16(result, position + 4, 2);
        store_u16(result, position + 6, 0);
        position += 8;
        for(const PathRecord &path : prefix.settings.paths)
        {
            store_u16(result, position, static_cast<uint16_t>(path.scroller_top));
            store_fixed_segments(result.data() + position + 2, 80, path.path_segments);
            store_fixed_segments(result.data() + position + 82, 16, path.wildcard_segments);
            position += 98;
        }
        std::copy(prefix.settings.settings.begin(), prefix.settings.settings.end(), result.begin() + static_cast<std::ptrdiff_t>(position));
        position += prefix.settings.settings.size();
        store_u32(result, position, 126);
        store_u16(result, position + 4, 5);
        store_u16(result, position + 6, 0);
        position += 8;
        for(const auto &color : prefix.settings.menu_colors)
        {
            std::copy(color.begin(), color.end(), result.begin() + static_cast<std::ptrdiff_t>(position));
            position += 3;
        }
        std::copy(prefix.settings.ink_strengths.begin(), prefix.settings.ink_strengths.end(), result.begin() + static_cast<std::ptrdiff_t>(position));
    }
    else
    {
        result.resize(72);
        store_u32(result, 0, 72);
        store_u16(result, 4, kPrefixSignature);
        store_u32(result, 6, 66);
        store_u16(result, 10, 3);
        store_u16(result, 12, 0);
        store_u16(result, 14, static_cast<uint16_t>(prefix.cel.center_x));
        store_u16(result, 16, static_cast<uint16_t>(prefix.cel.center_y));
        store_u16(result, 18, static_cast<uint16_t>(prefix.cel.stretch_x));
        store_u16(result, 20, static_cast<uint16_t>(prefix.cel.stretch_y));
        store_u16(result, 22, static_cast<uint16_t>(prefix.cel.rotation_x));
        store_u16(result, 24, static_cast<uint16_t>(prefix.cel.rotation_y));
        store_u16(result, 26, static_cast<uint16_t>(prefix.cel.rotation_z));
        store_u16(result, 28, static_cast<uint16_t>(prefix.cel.current_frame));
        store_u32(result, 30, static_cast<uint32_t>(prefix.cel.next_frame_offset));
        store_u16(result, 34, static_cast<uint16_t>(prefix.cel.transparent_color));
    }
    return result;
}


void append_chunk_header(std::vector<uint8_t> &chunk, uint16_t type)
{
    chunk.resize(6);
    store_u16(chunk, 4, type);
}

/*
 * The standard FLC compression routines below are derived from Animator Pro.
 *
 * BSD 3-Clause License
 * Copyright (c) 1989-1994, Jim Kent. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the copyright holder nor the names of its
 *    contributors may be used to endorse or promote products derived from
 *    this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

void finish_even_chunk(std::vector<uint8_t> &chunk)
{
    if((chunk.size() & 1) != 0)
        chunk.push_back(0);
    if(chunk.size() > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("FLC chunk is too large");
    store_u32(chunk, 0, static_cast<uint32_t>(chunk.size()));
}


void encode_brun_line(const uint8_t *source, uint32_t count, std::vector<uint8_t> &output)
{
    const size_t operation_position = output.size();
    output.push_back(0);
    uint32_t operation_count = 0;
    const uint8_t *literal_start = source;
    uint32_t literal_count = 0;
    auto save_literals = [&]()
    {
        while(literal_count != 0)
        {
            const uint32_t block = std::min<uint32_t>(literal_count, 127);
            output.push_back(static_cast<uint8_t>(-static_cast<int32_t>(block)));
            output.insert(output.end(), literal_start, literal_start + block);
            literal_start += block;
            literal_count -= block;
            ++operation_count;
        }
    };
    while(count != 0)
    {
        if(count < 3)
        {
            literal_count += count;
            count = 0;
            save_literals();
            break;
        }
        const uint32_t maximum = std::min<uint32_t>(count, 127);
        uint32_t run = 1;
        while(run < maximum && source[run] == source[0])
            ++run;
        if(run >= 3)
        {
            save_literals();
            output.push_back(static_cast<uint8_t>(run));
            output.push_back(*source);
            ++operation_count;
            source += run;
            count -= run;
            literal_start = source;
        }
        else
        {
            ++literal_count;
            ++source;
            --count;
        }
    }
    output[operation_position] = static_cast<uint8_t>(operation_count);
}


std::vector<uint8_t> encode_byte_run(const Image &image, bool *overflow = nullptr)
{
    if(overflow != nullptr)
        *overflow = false;
    std::vector<uint8_t> result;
    append_chunk_header(result, kByteRunChunk);
    for(uint32_t row = 0; row < image.height; ++row)
    {
        encode_brun_line(image.pixels.data() + static_cast<size_t>(row) * image.width, image.width, result);
        if(result.size() - 6 >= image.pixels.size())
        {
            if(overflow != nullptr)
            {
                *overflow = true;
                return {};
            }
            throw std::runtime_error("BRUN output exceeds the original writer's compression budget");
        }
    }
    finish_even_chunk(result);
    return result;
}


std::vector<uint8_t> encode_palette(const Image *previous, const Image &current)
{
    std::vector<uint8_t> result;
    append_chunk_header(result, kPaletteChunk);
    const size_t packet_count_offset = result.size();
    append_u16(result, 0);
    uint16_t packet_count = 0;
    if(previous == nullptr)
    {
        result.push_back(0);
        result.push_back(0);
        for(const auto &color : current.palette)
            result.insert(result.end(), color.begin(), color.end());
        packet_count = 1;
    }
    else
    {
        uint32_t color = 0;
        while(color < 256)
        {
            uint32_t skip = 0;
            while(color + skip < 256 && previous->palette[color + skip] == current.palette[color + skip])
                ++skip;
            color += skip;
            if(color == 256)
                break;
            uint32_t difference = 0;
            while(color + difference < 256)
            {
                if(previous->palette[color + difference] == current.palette[color + difference])
                    break;
                ++difference;
            }
            while(color + difference < 256 && difference != 256 && previous->palette[color + difference] != current.palette[color + difference])
                ++difference;
            if(skip > 255 || difference == 0 || difference > 256)
                throw std::runtime_error("palette delta cannot be represented");
            result.push_back(static_cast<uint8_t>(skip));
            result.push_back(static_cast<uint8_t>(difference));
            for(uint32_t index = 0; index < difference; ++index)
                result.insert(result.end(), current.palette[color + index].begin(), current.palette[color + index].end());
            color += difference;
            ++packet_count;
        }
    }
    if(packet_count == 0)
        return {};
    store_u16(result, packet_count_offset, packet_count);
    finish_even_chunk(result);
    return result;
}


uint16_t line_word(const uint8_t *line, size_t index)
{
    return static_cast<uint16_t>(line[index * 2] | static_cast<uint16_t>(line[index * 2 + 1]) << 8);
}


void append_word(std::vector<uint8_t> &output, uint16_t value)
{
    append_u16(output, value);
}

struct Ss2LineEncoder
{
    std::vector<uint8_t> &output;
    const std::vector<uint16_t> &current;
    uint16_t operation_count{};

    void save_copy(int skips, int data, int count)
    {
        if(count <= 127)
        {
            output.push_back(static_cast<uint8_t>(skips << 1));
            output.push_back(static_cast<uint8_t>(count));
            for(int index = 0; index < count; ++index)
                append_word(output, current[static_cast<size_t>(data + index)]);
            ++operation_count;
            return;
        }
        while(count > 0)
        {
            const int block = std::min(count, 127);
            output.push_back(static_cast<uint8_t>(skips << 1));
            output.push_back(static_cast<uint8_t>(block));
            for(int index = 0; index < block; ++index)
                append_word(output, current[static_cast<size_t>(data + index)]);
            ++operation_count;
            data += block;
            count -= block;
            skips = 0;
        }
    }


    void save_run(int skips, uint16_t value, int count)
    {
        if(count <= 127)
        {
            output.push_back(static_cast<uint8_t>(skips << 1));
            output.push_back(static_cast<uint8_t>(-count));
            append_word(output, value);
            ++operation_count;
            return;
        }
        while(count > 0)
        {
            const int block = std::min(count, 127);
            output.push_back(static_cast<uint8_t>(skips << 1));
            output.push_back(static_cast<uint8_t>(-block));
            append_word(output, value);
            ++operation_count;
            count -= block;
            skips = 0;
        }
    }
};

uint16_t encode_ss2_line(const std::vector<uint16_t> &previous, const std::vector<uint16_t> &current, int skipped, std::vector<uint8_t> &output)
{
    const size_t count_position = output.size();
    append_u16(output, 0);
    Ss2LineEncoder encoder{ output, current };
    const int end = static_cast<int>(current.size());
    int current_position = 0;
    int previous_position = 0;
    while(skipped > 127)
    {
        encoder.save_copy(127, current_position + 127, 1);
        current_position += 128;
        previous_position += 128;
        skipped -= 128;
    }
    int skip_count = skipped;
    int initial_skips = skipped;
    current_position += skipped - 1;
    previous_position += skipped - 1;
    uint16_t value = 0;
    uint16_t last_value = 0;
    int run_count = 0;
    int copy_count = 0;

skipping:
    ++current_position;
    if(current_position >= end)
        goto finish;
    ++previous_position;
    value = current[static_cast<size_t>(current_position)];
    if(previous[static_cast<size_t>(previous_position)] == value)
    {
        ++skip_count;
        goto skipping;
    }

difference_one:
    ++current_position;
    if(current_position >= end)
    {
        while((initial_skips = skip_count) > 127)
        {
            encoder.save_copy(127, current_position - skip_count + 126, 1);
            skip_count -= 128;
        }
        encoder.save_copy(skip_count, current_position - 1, 1);
        goto finish;
    }
    while((initial_skips = skip_count) > 127)
    {
        encoder.save_copy(127, current_position - skip_count + 126, 1);
        skip_count -= 128;
    }
    skip_count = 0;
    last_value = value;
    ++previous_position;
    value = current[static_cast<size_t>(current_position)];
    if(previous[static_cast<size_t>(previous_position)] == value)
        skip_count = 1;
    if(value == last_value)
        goto run_two;
    goto copy_two;

copy_two:
    ++current_position;
    if(current_position >= end)
    {
        encoder.save_copy(initial_skips, current_position - 2, 2 - skip_count);
        goto finish;
    }
    last_value = value;
    ++previous_position;
    value = current[static_cast<size_t>(current_position)];
    if(previous[static_cast<size_t>(previous_position)] == value)
    {
        ++skip_count;
        if(skip_count >= 2)
        {
            encoder.save_copy(initial_skips, current_position - 2, 1);
            goto skipping;
        }
    }
    else
    {
        skip_count = 0;
    }
    run_count = value == last_value ? 2 : 1;
    copy_count = 3;

copying:
    ++current_position;
    if(current_position >= end)
    {
        encoder.save_copy(initial_skips, current_position - copy_count, copy_count - skip_count);
        goto finish;
    }
    last_value = value;
    ++copy_count;
    ++previous_position;
    value = current[static_cast<size_t>(current_position)];
    if(previous[static_cast<size_t>(previous_position)] == value)
    {
        ++skip_count;
        if(skip_count >= 2)
        {
            encoder.save_copy(initial_skips, current_position + 1 - copy_count, copy_count - skip_count);
            goto skipping;
        }
    }
    else
    {
        skip_count = 0;
    }
    if(value == last_value)
    {
        ++run_count;
        if(run_count >= 4)
        {
            encoder.save_copy(initial_skips, current_position + 1 - copy_count, copy_count - run_count);
            initial_skips = 0;
            goto running;
        }
    }
    else
    {
        run_count = 1;
    }
    goto copying;

run_two:
    ++current_position;
    if(current_position >= end)
    {
        encoder.save_run(initial_skips, last_value, 2 - skip_count);
        goto finish;
    }
    last_value = value;
    ++previous_position;
    value = current[static_cast<size_t>(current_position)];
    if(previous[static_cast<size_t>(previous_position)] == value)
        ++skip_count;
    else
        skip_count = 0;
    if(value == last_value)
    {
        run_count = 3;
        goto running;
    }
    if(skip_count == 2)
    {
        encoder.save_copy(initial_skips, current_position - 2, 1);
        goto skipping;
    }
    if(skip_count == 1)
    {
        encoder.save_run(initial_skips, last_value, 2);
        goto skipping;
    }
    run_count = 1;
    copy_count = 3;
    goto copying;

running:
    ++current_position;
    if(current_position >= end)
    {
        encoder.save_run(initial_skips, last_value, run_count - skip_count);
        goto finish;
    }
    last_value = value;
    value = current[static_cast<size_t>(current_position)];
    ++previous_position;
    if(value == last_value)
        ++run_count;
    else
    {
        encoder.save_run(initial_skips, last_value, run_count - skip_count);
        if(previous[static_cast<size_t>(previous_position)] == value)
        {
            ++skip_count;
            goto skipping;
        }
        goto difference_one;
    }
    if(previous[static_cast<size_t>(previous_position)] == value)
    {
        ++skip_count;
        if(skip_count >= 3)
        {
            encoder.save_run(initial_skips, last_value, run_count - skip_count);
            goto skipping;
        }
    }
    else
    {
        skip_count = 0;
    }
    goto running;

finish:
    store_u16(output, count_position, encoder.operation_count);
    return encoder.operation_count;
}


std::vector<uint8_t> encode_delta(const Image &previous, const Image &current, bool *overflow = nullptr)
{
    if(overflow != nullptr)
        *overflow = false;
    std::vector<uint8_t> result;
    append_chunk_header(result, kDeltaChunk);
    const size_t line_count_position = result.size();
    append_u16(result, 0);
    uint16_t encoded_lines = 0;
    uint32_t line_skip = 0;
    const uint32_t word_count = current.width / 2;
    for(uint32_t row = 0; row < current.height; ++row)
    {
        const size_t pixel_count = static_cast<size_t>(current.width) * current.height;
        const size_t compression_budget = pixel_count - pixel_count / 16;
        if(result.size() - 6 > compression_budget)
        {
            if(overflow != nullptr)
            {
                *overflow = true;
                return {};
            }
            throw std::runtime_error("SS2 output exceeds the original writer's compression budget");
        }
        const uint8_t *old_line = previous.pixels.data() + static_cast<size_t>(row) * current.width;
        const uint8_t *new_line = current.pixels.data() + static_cast<size_t>(row) * current.width;
        uint32_t first_difference = 0;
        while(first_difference < word_count && line_word(old_line, first_difference) == line_word(new_line, first_difference))
            ++first_difference;
        bool last_changed = (current.width & 1) != 0 && old_line[current.width - 1] != new_line[current.width - 1];
        if(first_difference == word_count && !last_changed)
        {
            ++line_skip;
            continue;
        }
        if(line_skip != 0)
        {
            if(line_skip > 16384)
                throw std::runtime_error("SS2 line skip is too large");
            append_word(result, static_cast<uint16_t>(-static_cast<int32_t>(line_skip)));
            line_skip = 0;
        }
        if(last_changed)
            append_word(result, static_cast<uint16_t>(0x8000 | new_line[current.width - 1]));
        std::vector<uint16_t> old_words(word_count);
        std::vector<uint16_t> new_words(word_count);
        for(uint32_t index = 0; index < word_count; ++index)
        {
            old_words[index] = line_word(old_line, index);
            new_words[index] = line_word(new_line, index);
        }
        uint16_t operations = 0;
        if(word_count == 1)
        {
            if(old_words[0] != new_words[0])
            {
                append_u16(result, 1);
                result.push_back(0);
                result.push_back(1);
                append_word(result, new_words[0]);
                operations = 1;
            }
        }
        else if(word_count != 0)
        {
            operations = encode_ss2_line(old_words, new_words, static_cast<int>(first_difference), result);
        }
        if(operations == 0 && !last_changed)
            throw std::runtime_error("internal SS2 empty-line error");
        if(operations == 0 && last_changed)
            append_u16(result, 0);
        ++encoded_lines;
    }
    if(encoded_lines == 0)
        return {};
    store_u16(result, line_count_position, encoded_lines);
    finish_even_chunk(result);
    return result;
}


std::vector<uint8_t> encode_copy(const Image &image)
{
    std::vector<uint8_t> result;
    append_chunk_header(result, kCopyChunk);
    result.insert(result.end(), image.pixels.begin(), image.pixels.end());
    if((result.size() & 1) != 0)
        result.push_back(0);
    store_u32(result, 0, static_cast<uint32_t>(image.pixels.size() + 4));
    return result;
}


std::pair<uint16_t, uint16_t> postage_dimensions(uint16_t width, uint16_t height)
{
    uint32_t stamp_width = static_cast<uint32_t>(width) * 63 / height;
    uint32_t stamp_height = 0;
    if(stamp_width > 100)
    {
        stamp_width = 100;
        stamp_height = static_cast<uint32_t>(height) * 100 / width;
    }
    else
    {
        stamp_height = 63;
    }
    return { static_cast<uint16_t>(std::max<uint32_t>(1, stamp_width)), static_cast<uint16_t>(std::max<uint32_t>(1, stamp_height)) };
}


std::vector<uint8_t> encode_postage(const Image &image)
{
    const auto [stamp_width, stamp_height] = postage_dimensions(image.width, image.height);
    std::array<uint8_t, 256> translation{};
    for(size_t index = 0; index < translation.size(); ++index)
    {
        const auto &color = image.palette[index];
        translation[index] = static_cast<uint8_t>((6 * color[0] / 256) * 36 + (6 * color[1] / 256) * 6 + 6 * color[2] / 256);
    }
    std::vector<uint8_t> result(18);
    store_u16(result, 4, kPostageStampChunk);
    store_u16(result, 6, stamp_height);
    store_u16(result, 8, stamp_width);
    store_u16(result, 10, 1);
    const uint32_t source_square = static_cast<uint32_t>(image.width) * image.height;
    if(static_cast<uint32_t>(stamp_width) * stamp_height > source_square - source_square / 3)
    {
        store_u16(result, 16, kPostageStampChunk);
        result.insert(result.end(), translation.begin(), translation.end());
    }
    else
    {
        store_u16(result, 16, kByteRunChunk);
        std::vector<uint16_t> x_table(stamp_width);
        int source_x = 0;
        int error = stamp_width - (image.width >> 1);
        for(uint32_t x = 0; x < stamp_width; ++x)
        {
            x_table[x] = static_cast<uint16_t>(source_x);
            error -= image.width;
            while(error <= 0)
            {
                ++source_x;
                error += stamp_width;
            }
        }
        int source_y = 0;
        error = stamp_height - (image.height >> 1);
        std::vector<uint8_t> line(stamp_width);
        for(uint32_t y = 0; y < stamp_height; ++y)
        {
            for(uint32_t x = 0; x < stamp_width; ++x)
                line[x] = translation[image.pixels[static_cast<size_t>(source_y) * image.width + x_table[x]]];
            encode_brun_line(line.data(), stamp_width, result);
            error -= image.height;
            while(error <= 0)
            {
                ++source_y;
                error += stamp_height;
            }
        }
        if(result.size() > 18 + 100 * 62)
        {
            result.resize(18);
            store_u16(result, 16, kCopyChunk);
            source_y = 0;
            error = stamp_height - (image.height >> 1);
            for(uint32_t y = 0; y < stamp_height; ++y)
            {
                for(uint32_t x = 0; x < stamp_width; ++x)
                    result.push_back(translation[image.pixels[static_cast<size_t>(source_y) * image.width + x_table[x]]]);
                error -= image.height;
                while(error <= 0)
                {
                    ++source_y;
                    error += stamp_height;
                }
            }
        }
    }
    if((result.size() & 1) != 0)
        result.push_back(0);
    store_u32(result, 0, static_cast<uint32_t>(result.size()));
    store_u32(result, 12, static_cast<uint32_t>(result.size() - 12));
    return result;
}


std::vector<uint8_t> audio_format_chunk(const PcmFormat &format)
{
    std::vector<uint8_t> result;
    append_chunk_header(result, kAudioFormatChunk);
    result.insert(result.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    append_u32(result, format.length_marker);
    append_u16(result, format.format_tag);
    append_u16(result, format.channels);
    append_u32(result, format.samples_per_second);
    append_u32(result, format.average_bytes_per_second);
    append_u16(result, format.block_alignment);
    append_u16(result, format.bits_per_sample);
    store_u32(result, 0, static_cast<uint32_t>(result.size()));
    return result;
}


std::vector<uint8_t> audio_data_chunk(uint16_t type, const std::vector<uint8_t> &audio, size_t offset, uint32_t size)
{
    if(offset > audio.size() || size > audio.size() - offset)
        throw std::runtime_error("audio block schedule exceeds the WAV data");
    std::vector<uint8_t> result;
    append_chunk_header(result, type);
    result.insert(result.end(), audio.begin() + static_cast<std::ptrdiff_t>(offset), audio.begin() + static_cast<std::ptrdiff_t>(offset + size));
    store_u32(result, 0, static_cast<uint32_t>(result.size()));
    return result;
}


std::optional<uint8_t> inspect_generated_padding(ChunkKind kind, const std::vector<uint8_t> &chunk, const Image &previous, const Image &current)
{
    Image decoded = previous;
    switch(kind)
    {
    case ChunkKind::Postage:
        return validate_postage_stamp(chunk, 0, chunk.size());
    case ChunkKind::Palette:
        return decode_palette(chunk, 6, chunk.size(), decoded);
    case ChunkKind::ByteRun:
        decoded = current;
        return decode_byte_run(chunk, 6, chunk.size(), decoded);
    case ChunkKind::Delta:
        return decode_delta(chunk, 6, chunk.size(), decoded);
    case ChunkKind::Copy:
        return current.pixels.size() % 2 != 0 ? std::optional<uint8_t>(chunk.back()) : std::nullopt;
    default:
        return std::nullopt;
    }
}


bool images_equal_pixels(const Image &left, const Image &right)
{
    return left.width == right.width && left.height == right.height && left.pixels == right.pixels;
}


bool images_equal_palette(const Image &left, const Image &right)
{
    return left.palette == right.palette;
}


std::array<uint8_t, 256> canonical_palette_indices(const Image &image)
{
    std::array<uint8_t, 256> indices{};
    for(size_t index = 0; index < indices.size(); ++index)
    {
        indices[index] = static_cast<uint8_t>(index);
        for(size_t earlier = 0; earlier < index; ++earlier)
            if(image.palette[index] == image.palette[earlier])
            {
                indices[index] = static_cast<uint8_t>(earlier);
                break;
            }
    }
    return indices;
}


void restore_authoring_palette_indices(Animation &animation, const std::vector<uint8_t> &source)
{
    const bool custom = std::any_of(animation.frames.begin(), animation.frames.end(), [](const Frame &frame)
        { return std::any_of(frame.chunks.begin(), frame.chunks.end(), [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::Custom || chunk.kind == ChunkKind::CountedCustom; }); });
    if(!custom)
        return;
    std::array<uint64_t, 256> frequency{};
    struct AliasChange
    {
        size_t frame;
        size_t pixel;
        uint8_t value;
    };
    std::vector<AliasChange> changes;
    for(size_t index = 0; index < animation.frames.size(); ++index)
    {
        const Frame &frame = animation.frames[index];
        const bool standard = std::any_of(frame.chunks.begin(), frame.chunks.end(),
            [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::ByteRun || chunk.kind == ChunkKind::Delta || chunk.kind == ChunkKind::Copy || chunk.kind == ChunkKind::RedundantDeltaData; });
        if(!standard)
            continue;
        for(uint8_t pixel : frame.image.pixels)
            ++frequency[pixel];
        if(index == 0)
            continue;
        const Image &previous = animation.frames[index - 1].image;
        for(size_t pixel = 0; pixel < previous.pixels.size(); ++pixel)
        {
            const uint8_t old_value = previous.pixels[pixel], new_value = frame.image.pixels[pixel];
            if(old_value != new_value && previous.palette[old_value] == frame.image.palette[new_value])
                changes.push_back({ index - 1, pixel, old_value });
        }
    }
    // Custom compression merges identical palette colors. Retained Animator
    // chunks still use the author's indices; restore those aliases in the BMPs
    // so the standard compressor sees the same indexed comparison images.
    for(Frame &frame : animation.frames)
    {
        const auto canonical = canonical_palette_indices(frame.image);
        std::array<uint8_t, 256> restored{};
        for(size_t index = 0; index < restored.size(); ++index)
        {
            restored[index] = static_cast<uint8_t>(index);
            if(canonical[index] != index)
                continue;
            uint64_t best = 0;
            for(size_t alias = index + 1; alias < restored.size(); ++alias)
                if(canonical[alias] == index && frequency[alias] > best)
                {
                    best = frequency[alias];
                    restored[index] = static_cast<uint8_t>(alias);
                }
        }
        for(uint8_t &pixel : frame.image.pixels)
            pixel = restored[pixel];
    }
    size_t frame_offset = read_u32(source, 80);
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        size_t chunk_offset = frame_offset + 16;
        for(const ChunkPlan &plan : animation.frames[frame_index].chunks)
        {
            const size_t chunk_size = read_u16(source, chunk_offset + 4) == kCopyChunk ? animation.frames[frame_index].image.pixels.size() + 6 : read_u32(source, chunk_offset);
            if(frame_index != 0 && plan.kind == ChunkKind::Delta)
            {
                const auto matches_source = [&](const Image &previous)
                {
                    bool overflow = false;
                    auto encoded = encode_delta(previous, animation.frames[frame_index].image, &overflow);
                    if(plan.alignment_padding && !encoded.empty())
                        encoded.back() = *plan.alignment_padding;
                    return encoded.size() == chunk_size && std::equal(encoded.begin(), encoded.end(), source.begin() + static_cast<std::ptrdiff_t>(chunk_offset));
                };
                if(!matches_source(animation.frames[frame_index - 1].image))
                {
                    Image candidate = animation.frames[frame_index - 1].image;
                    for(const AliasChange &change : changes)
                        if(change.frame == frame_index - 1)
                            candidate.pixels[change.pixel] = change.value;
                    if(!matches_source(candidate))
                    {
                        // A retained delta can erase an invisible rectangle of
                        // an aliased background color (LOGO1's ring does this).
                        // Its write coverage constrains the lost source indices.
                        Image zero = candidate, ones = candidate;
                        std::fill(zero.pixels.begin(), zero.pixels.end(), 0);
                        std::fill(ones.pixels.begin(), ones.pixels.end(), 255);
                        decode_delta(source, chunk_offset + 6, chunk_offset + chunk_size, zero);
                        decode_delta(source, chunk_offset + 6, chunk_offset + chunk_size, ones);
                        for(size_t pixel = 0; pixel < candidate.pixels.size(); ++pixel)
                        {
                            const uint8_t value = animation.frames[frame_index].image.pixels[pixel];
                            if(zero.pixels[pixel] != ones.pixels[pixel] || candidate.pixels[pixel] != value)
                                continue;
                            for(size_t alias = 0; alias < candidate.palette.size(); ++alias)
                                if(alias != value && candidate.palette[alias] == candidate.palette[value])
                                {
                                    candidate.pixels[pixel] = static_cast<uint8_t>(alias);
                                    break;
                                }
                        }
                    }
                    if(matches_source(candidate))
                        for(size_t pixel = 0; pixel < candidate.pixels.size(); ++pixel)
                            if(candidate.pixels[pixel] != animation.frames[frame_index - 1].image.pixels[pixel])
                            {
                                const uint8_t value = candidate.pixels[pixel];
                                for(size_t index = frame_index - 1;; --index)
                                {
                                    Frame &frame = animation.frames[index];
                                    const bool standard = std::any_of(frame.chunks.begin(), frame.chunks.end(),
                                        [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::ByteRun || chunk.kind == ChunkKind::Delta || chunk.kind == ChunkKind::Copy; });
                                    if(standard || frame.image.palette[frame.image.pixels[pixel]] != candidate.palette[value])
                                        break;
                                    frame.image.pixels[pixel] = value;
                                    if(index == 0)
                                        break;
                                }
                            }
                }
            }
            chunk_offset += chunk_size;
        }
        frame_offset += read_u32(source, frame_offset);
    }
}


bool images_equal(const Image &left, const Image &right)
{
    return images_equal_pixels(left, right) && images_equal_palette(left, right);
}


bool is_encoded_image_chunk(ChunkKind kind)
{
    return kind == ChunkKind::Palette || kind == ChunkKind::ByteRun || kind == ChunkKind::Delta || kind == ChunkKind::Copy || kind == ChunkKind::Custom || kind == ChunkKind::CountedCustom
        || kind == ChunkKind::DisabledData;
}


std::vector<uint32_t> encoded_frame_numbers(const Animation &animation)
{
    std::vector<uint32_t> result;
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
        if(std::any_of(animation.frames[frame_index].chunks.begin(), animation.frames[frame_index].chunks.end(), [](const ChunkPlan &chunk) { return is_encoded_image_chunk(chunk.kind); }))
            result.push_back(static_cast<uint32_t>(frame_index + 1));
    return result;
}


std::vector<bool> encoded_frame_mask(const Animation &animation, const std::vector<uint32_t> &frame_numbers)
{
    std::vector<bool> result(animation.frames.size());
    for(uint32_t frame_number : frame_numbers)
    {
        if(frame_number == 0 || frame_number > result.size() || result[frame_number - 1])
            throw std::runtime_error("encoded frame list contains an invalid or duplicate frame");
        result[frame_number - 1] = true;
    }
    if(result.empty() || !result.front())
        throw std::runtime_error("the first physical frame must contain encoded image data");
    return result;
}


size_t assign_bitmap_names(Animation &animation, std::string_view component_base, const std::vector<uint32_t> &frame_numbers)
{
    const std::vector<bool> mask = encoded_frame_mask(animation, frame_numbers);
    size_t component_count = 0;
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        Frame &frame = animation.frames[frame_index];
        frame.bitmap_name.clear();
        if(mask[frame_index])
        {
            frame.bitmap_name = make_bitmap_name(component_base, frame_index + 1);
            ++component_count;
        }
    }
    return component_count;
}


void copy_bitmap_component_images(Animation &destination, const Animation &source, const std::vector<uint32_t> &frame_numbers)
{
    if(destination.frames.size() != source.frames.size())
        throw std::runtime_error("internal frame sequence size mismatch");
    const std::vector<bool> mask = encoded_frame_mask(source, frame_numbers);
    Image active;
    for(size_t frame_index = 0; frame_index < source.frames.size(); ++frame_index)
    {
        if(mask[frame_index])
        {
            destination.frames[frame_index].image = source.frames[frame_index].image;
        }
        else
        {
            if(frame_index == 0 || !images_equal(active, source.frames[frame_index].image))
                throw std::runtime_error("frame without encoded image data changes the indexed image");
            destination.frames[frame_index].image = active;
        }
        active = source.frames[frame_index].image;
    }
}


uint32_t default_audio_block_size(const PcmFormat &format)
{
    uint64_t block_size = static_cast<uint64_t>(format.channels) * (format.bits_per_sample / 8) * 32000;
    if(format.samples_per_second >= 11000)
    {
        block_size *= format.samples_per_second / 11000;
    }
    else
    {
        const uint32_t divisor = 12000 / format.samples_per_second;
        if(divisor == 0)
            throw std::runtime_error("PCM sample rate cannot produce an audio block size");
        block_size /= divisor;
    }
    if(block_size == 0 || block_size > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("derived audio block size is outside the FLC format range");
    return static_cast<uint32_t>(block_size);
}


void derive_audio_chunks(Animation &animation, uint32_t block_size)
{
    for(Frame &frame : animation.frames)
        std::erase_if(frame.chunks, [](const ChunkPlan &chunk)
            { return chunk.kind == ChunkKind::AudioFormat || chunk.kind == ChunkKind::InitialAudio || chunk.kind == ChunkKind::Audio || chunk.kind == ChunkKind::AudioStop; });
    if(!animation.audio_format)
    {
        if(!animation.audio.empty())
            throw std::runtime_error("PCM data is present without an audio format");
        return;
    }
    if(animation.frames.size() < 3 || animation.header.frame_count < 2 || animation.header.speed == 0 || animation.audio.empty())
        throw std::runtime_error("audio requires PCM data, a positive frame duration, and at least two playback frames");
    const PcmFormat &format = *animation.audio_format;
    if(block_size == 0 || block_size > std::numeric_limits<uint32_t>::max() - 6 || block_size % format.block_alignment != 0 || animation.audio.size() % format.block_alignment != 0)
        throw std::runtime_error("audio block and WAV sizes must be aligned to complete PCM samples");

    animation.frames.front().chunks.push_back({ ChunkKind::AudioFormat, 0, std::nullopt });
    size_t audio_offset = 0;
    const size_t initial_size = std::min<size_t>(static_cast<uint64_t>(block_size) * 2, animation.audio.size());
    if(initial_size > std::numeric_limits<uint32_t>::max() - 6)
        throw std::runtime_error("initial audio block exceeds the FLC chunk-size limit");
    animation.frames[1].chunks.push_back({ ChunkKind::InitialAudio, static_cast<uint32_t>(initial_size), std::nullopt });
    audio_offset += initial_size;

    const double command_time = static_cast<double>(animation.header.speed) * 0.001;
    const double block_time = static_cast<double>(block_size) / format.block_alignment / format.samples_per_second;
    double current_time = 0.0;
    double phase = block_time + 6.0 * command_time;
    for(size_t frame_number = 1; frame_number < animation.header.frame_count; ++frame_number)
    {
        if(frame_number != 1 && frame_number != 2 && current_time + command_time / 2.0 >= phase)
        {
            if(audio_offset < animation.audio.size())
            {
                const size_t size = std::min<size_t>(block_size, animation.audio.size() - audio_offset);
                animation.frames[frame_number - 1].chunks.push_back({ ChunkKind::Audio, static_cast<uint32_t>(size), std::nullopt });
                audio_offset += size;
            }
            phase += block_time - command_time;
        }
        current_time += command_time;
    }
    animation.frames[animation.header.frame_count - 1].chunks.push_back({ ChunkKind::AudioStop, 0, std::nullopt });
    if(audio_offset != animation.audio.size())
        throw std::runtime_error("WAV data is too long for the animation's derived audio block schedule");
}


void derive_audio_chunks(Animation &animation)
{
    if(!animation.audio_format)
    {
        derive_audio_chunks(animation, 0);
        return;
    }
    derive_audio_chunks(animation, animation.audio_block_size_override.value_or(default_audio_block_size(*animation.audio_format)));
}


bool audio_schedules_equal(const Animation &left, const Animation &right)
{
    if(left.frames.size() != right.frames.size())
        return false;
    for(size_t frame_index = 0; frame_index < left.frames.size(); ++frame_index)
    {
        std::vector<std::pair<ChunkKind, uint32_t>> left_audio;
        std::vector<std::pair<ChunkKind, uint32_t>> right_audio;
        const auto collect = [](const Frame &frame, std::vector<std::pair<ChunkKind, uint32_t>> &chunks)
        {
            for(const ChunkPlan &chunk : frame.chunks)
                if(chunk.kind == ChunkKind::AudioFormat || chunk.kind == ChunkKind::InitialAudio || chunk.kind == ChunkKind::Audio || chunk.kind == ChunkKind::AudioStop)
                    chunks.emplace_back(chunk.kind, chunk.audio_size);
        };
        collect(left.frames[frame_index], left_audio);
        collect(right.frames[frame_index], right_audio);
        if(left_audio != right_audio)
            return false;
    }
    return true;
}


std::optional<uint32_t> analyze_audio_block_size(const Animation &animation)
{
    if(!animation.audio_format)
        return std::nullopt;
    const uint32_t default_size = default_audio_block_size(*animation.audio_format);
    Animation derived = animation;
    derive_audio_chunks(derived, default_size);
    if(audio_schedules_equal(animation, derived))
        return std::nullopt;

    if(animation.frames.size() < 2)
        throw std::runtime_error("audio schedule has no initial-data frame");
    const auto initial = std::find_if(animation.frames[1].chunks.begin(), animation.frames[1].chunks.end(), [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::InitialAudio; });
    if(initial == animation.frames[1].chunks.end() || initial->audio_size < 2 || (initial->audio_size & 1) != 0)
        throw std::runtime_error("audio schedule cannot be represented by a derived block size");
    const uint32_t exceptional_size = initial->audio_size / 2;
    derived = animation;
    derive_audio_chunks(derived, exceptional_size);
    if(!audio_schedules_equal(animation, derived))
        throw std::runtime_error("audio schedule cannot be represented by the P256MOVI timing model");
    return exceptional_size;
}


void derive_standard_visual_chunks(Animation &animation)
{
    Image previous;
    previous.width = animation.header.width;
    previous.height = animation.header.height;
    previous.pixels.resize(static_cast<size_t>(previous.width) * previous.height);
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        Frame &frame = animation.frames[frame_index];
        const std::vector<ChunkPlan> original_chunks = frame.chunks;
        std::vector<ChunkPlan> chunks;
        const auto append_visual = [&](ChunkKind kind) { chunks.push_back({ kind, 0, std::nullopt }); };
        if(frame_index == 0)
            append_visual(ChunkKind::Postage);
        if(frame_index == 0 || !images_equal_palette(previous, frame.image))
            append_visual(ChunkKind::Palette);
        if(frame_index == 0 || !images_equal_pixels(previous, frame.image))
        {
            if(frame_index == 0)
            {
                bool overflow = false;
                encode_byte_run(frame.image, &overflow);
                append_visual(overflow ? ChunkKind::Copy : ChunkKind::ByteRun);
            }
            else
            {
                bool overflow = false;
                encode_delta(previous, frame.image, &overflow);
                append_visual(overflow ? ChunkKind::Copy : ChunkKind::Delta);
            }
        }
        for(const ChunkPlan &chunk : original_chunks)
            if(chunk.kind == ChunkKind::AudioFormat || chunk.kind == ChunkKind::InitialAudio || chunk.kind == ChunkKind::Audio || chunk.kind == ChunkKind::AudioStop)
                chunks.push_back(chunk);
        frame.chunks = std::move(chunks);
        if(frame.mode != FrameMode::Disabled)
            frame.mode = frame_index + 1 == animation.frames.size() ? FrameMode::Ring : (frame.chunks.empty() ? FrameMode::Empty : FrameMode::Normal);
        previous = frame.image;
    }
}


std::array<uint16_t, 8> custom_compression_area(const Image &image, const std::vector<uint8_t> &standard)
{
    std::array<uint16_t, 8> area{ image.width, image.height, 0, 0, image.width, image.height, 0, 0 };
    if(standard.empty() || read_u16(standard, 4) != kDeltaChunk)
        return area;
    uint32_t left = image.width, right = 0, top = image.height, bottom = 0;
    size_t position = 8;
    uint32_t y = 0, lines = read_u16(standard, 6);
    while(lines != 0)
    {
        const int16_t control = read_i16(standard, position);
        position += 2;
        if(control < 0)
        {
            if((static_cast<uint16_t>(control) & 0x4000) != 0)
                y += static_cast<uint32_t>(-static_cast<int32_t>(control));
            else
            {
                left = std::min(left, static_cast<uint32_t>(image.width - 1));
                right = image.width;
                top = std::min(top, y);
                bottom = y + 1;
            }
            continue;
        }
        uint32_t x = 0;
        for(int packet = 0; packet < control; ++packet)
        {
            x += standard[position++];
            const int count = static_cast<int8_t>(standard[position++]);
            const uint32_t bytes = static_cast<uint32_t>(std::abs(count) * 2);
            if(bytes != 0)
            {
                left = std::min(left, x);
                right = std::max(right, x + bytes);
                top = std::min(top, y);
                bottom = y + 1;
            }
            x += bytes;
            position += count < 0 ? 2 : bytes;
        }
        ++y;
        --lines;
    }
    if(right > left && bottom > top)
    {
        area[0] = static_cast<uint16_t>(right - left);
        area[1] = static_cast<uint16_t>(bottom - top);
        area[2] = static_cast<uint16_t>(left);
        area[3] = static_cast<uint16_t>(top);
    }
    return area;
}


std::vector<uint8_t> encode_custom(const Image &previous, const Frame &frame, bool counted)
{
    const auto &area = frame.custom_area;
    const uint32_t width = area[0], height = area[1], left = area[2], top = area[3];
    if(width == 0 || height == 0 || width > 1024 || left + width > frame.image.width || top + height > frame.image.height)
        throw std::runtime_error("invalid custom compression rectangle");
    const auto palette = canonical_palette_indices(frame.image);
    const auto old_palette = canonical_palette_indices(previous);
    std::vector<uint8_t> pixels, old_pixels;
    pixels.reserve(static_cast<size_t>(width) * height);
    if(counted)
        old_pixels.reserve(static_cast<size_t>(width) * height);
    for(uint32_t y = 0; y < height; ++y)
        for(uint32_t x = 0; x < width; ++x)
        {
            const size_t index = static_cast<size_t>(top + y) * frame.image.width + left + x;
            pixels.push_back(palette[frame.image.pixels[index]]);
            if(counted)
                old_pixels.push_back(old_palette[previous.pixels[index]]);
        }
    const auto lines = custom_codec::encode_lines(pixels, width, old_pixels);
    std::vector<uint8_t> result;
    append_chunk_header(result, counted ? kCountedCustomChunk : kCustomChunk);
    for(size_t index = 0; index < 4; ++index)
        append_u16(result, area[index]);
    append_u16(result, frame.image.width);
    append_u16(result, frame.image.height);
    append_u16(result, 0);
    append_u16(result, counted ? 1 : 0);
    result.insert(result.end(), lines.begin(), lines.end());
    store_u32(result, 0, static_cast<uint32_t>(result.size()));
    return result;
}


void derive_custom_visual_chunks(Animation &animation)
{
    Image previous;
    previous.width = animation.header.width;
    previous.height = animation.header.height;
    previous.pixels.resize(static_cast<size_t>(previous.width) * previous.height);
    std::vector<bool> area_used(animation.encoding.custom_areas.size()), video_used(animation.encoding.video_overrides.size());
    for(size_t index = 0; index < animation.frames.size(); ++index)
    {
        Frame &frame = animation.frames[index];
        for(ChunkPlan &chunk : frame.chunks)
        {
            if(chunk.kind != ChunkKind::ByteRun && chunk.kind != ChunkKind::Delta && chunk.kind != ChunkKind::Copy)
                continue;
            auto standard = chunk.kind == ChunkKind::ByteRun ? encode_byte_run(frame.image) : chunk.kind == ChunkKind::Copy ? encode_copy(frame.image) : encode_delta(previous, frame.image);
            frame.custom_area = custom_compression_area(frame.image, standard);
            for(size_t area_index = 0; area_index < animation.encoding.custom_areas.size(); ++area_index)
            {
                const CustomAreaOverride &override = animation.encoding.custom_areas[area_index];
                if(override.frame_number == index + 1)
                {
                    std::copy(override.area.begin(), override.area.end(), frame.custom_area.begin());
                    area_used[area_index] = true;
                    // Keep authored bounds for unchanged components, and grow
                    // them when an edited BMP changes pixels outside the crop.
                    uint32_t left = frame.custom_area[2], top = frame.custom_area[3];
                    uint32_t right = left + frame.custom_area[0], bottom = top + frame.custom_area[1];
                    for(uint32_t y = 0; y < frame.image.height; ++y)
                        for(uint32_t x = 0; x < frame.image.width; ++x)
                        {
                            const size_t pixel = static_cast<size_t>(y) * frame.image.width + x;
                            if(frame.image.palette[frame.image.pixels[pixel]] != previous.palette[previous.pixels[pixel]])
                            {
                                left = std::min(left, x & ~1u);
                                right = std::max(right, std::min(static_cast<uint32_t>(frame.image.width), (x + 2) & ~1u));
                                top = std::min(top, y);
                                bottom = std::max(bottom, y + 1);
                            }
                        }
                    frame.custom_area[0] = static_cast<uint16_t>(right - left);
                    frame.custom_area[1] = static_cast<uint16_t>(bottom - top);
                    frame.custom_area[2] = static_cast<uint16_t>(left);
                    frame.custom_area[3] = static_cast<uint16_t>(top);
                }
            }
            if(frame.custom_area[0] <= 1024)
            {
                const bool counted = index != 0 && standard.size() * 3 <= static_cast<size_t>(frame.custom_area[0]) * frame.custom_area[1] * 2;
                const auto compressed = encode_custom(previous, frame, counted);
                if(compressed.size() < standard.size())
                    chunk.kind = counted ? ChunkKind::CountedCustom : ChunkKind::Custom;
            }
            for(size_t video_index = 0; video_index < animation.encoding.video_overrides.size(); ++video_index)
            {
                const VideoOverride &override = animation.encoding.video_overrides[video_index];
                if(override.frame_number == index + 1)
                {
                    chunk.kind = override.kind;
                    video_used[video_index] = true;
                }
            }
        }
        previous = frame.image;
    }
    if(std::find(area_used.begin(), area_used.end(), false) != area_used.end() || std::find(video_used.begin(), video_used.end(), false) != video_used.end())
        throw std::runtime_error("custom encoding override refers to a frame without a pixel update");
}


void apply_encoding_metadata(Animation &animation)
{
    derive_standard_visual_chunks(animation);
    if(animation.encoding.custom_codec)
        derive_custom_visual_chunks(animation);
    derive_audio_chunks(animation);
    for(const ExceptionalFrame &exception : animation.encoding.exceptional_frames)
    {
        Frame &frame = animation.frames[exception.number - 1];
        if(exception.kind == ExceptionalFrameKind::Disabled)
        {
            if(frame.chunks.size() != 1 || frame.chunks[0].kind != ChunkKind::Delta)
                throw std::runtime_error("disabled frame must derive to exactly one SS2 image chunk");
            frame.chunks = {
                { ChunkKind::DisabledData, 0, std::nullopt }
            };
            frame.mode = FrameMode::Disabled;
        }
        else
        {
            if(std::any_of(frame.chunks.begin(), frame.chunks.end(),
                   [](const ChunkPlan &chunk) {
                       return chunk.kind == ChunkKind::Postage || chunk.kind == ChunkKind::Palette || chunk.kind == ChunkKind::ByteRun || chunk.kind == ChunkKind::Delta
                           || chunk.kind == ChunkKind::Copy;
                   }))
                throw std::runtime_error("redundant-ss2 frame changes the derived indexed image");
            frame.chunks.insert(frame.chunks.begin(), { ChunkKind::RedundantDeltaData, 0, std::nullopt });
        }
    }
    if(animation.encoding.implicit_black_first)
    {
        Frame &frame = animation.frames.front();
        if(std::any_of(frame.image.pixels.begin(), frame.image.pixels.end(), [](uint8_t pixel) { return pixel != 0; }))
            throw std::runtime_error("implicit-black first-frame mode requires an all-zero indexed image");
        const auto original_size = frame.chunks.size();
        std::erase_if(frame.chunks, [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::ByteRun || chunk.kind == ChunkKind::Delta || chunk.kind == ChunkKind::Copy; });
        if(frame.chunks.size() == original_size)
            throw std::runtime_error("implicit-black first-frame mode has no derived video chunk to omit");
    }
    for(const PaddingOverride &padding : animation.encoding.padding)
    {
        Frame &frame = animation.frames[padding.frame_number - 1];
        const auto chunk = std::find_if(frame.chunks.begin(), frame.chunks.end(), [&padding](const ChunkPlan &candidate) { return candidate.kind == padding.chunk_kind; });
        if(chunk == frame.chunks.end())
            throw std::runtime_error("padding override refers to a chunk that is not generated for its frame");
        chunk->alignment_padding = padding.value;
    }
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        Frame &frame = animation.frames[frame_index];
        if(frame.mode != FrameMode::Disabled)
            frame.mode = frame_index + 1 == animation.frames.size() ? FrameMode::Ring : (frame.chunks.empty() ? FrameMode::Empty : FrameMode::Normal);
    }
}


std::vector<uint8_t> encode_animation(const Animation &animation)
{
    if(animation.frames.size() < 2 || animation.frames.size() > std::numeric_limits<uint16_t>::max())
        throw std::runtime_error("manifest must contain at least one frame and one final ring frame");
    if(animation.frames.back().mode != FrameMode::Ring || std::count_if(animation.frames.begin(), animation.frames.end(), [](const Frame &frame) { return frame.mode == FrameMode::Ring; }) != 1)
        throw std::runtime_error("manifest must designate exactly its final frame as the ring frame");
    if(animation.header.width == 0 || animation.header.height == 0 || animation.header.bits_per_pixel != 8)
        throw std::runtime_error("only nonempty 8-bit indexed animations can be built");
    if(animation.frames.size() - 1 > std::numeric_limits<uint16_t>::max())
        throw std::runtime_error("too many frames");
    const bool has_audio_chunks = std::any_of(animation.frames.begin(), animation.frames.end(),
        [](const Frame &frame)
        {
            return std::any_of(frame.chunks.begin(), frame.chunks.end(),
                [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::AudioFormat || chunk.kind == ChunkKind::InitialAudio || chunk.kind == ChunkKind::Audio; });
        });
    if(has_audio_chunks != animation.audio_format.has_value())
        throw std::runtime_error("audio chunks and the WAV component must either both be present or both be absent");

    std::vector<uint8_t> result(kHeaderSize);
    std::vector<uint8_t> prefix = encode_prefix(animation.prefix);
    result.insert(result.end(), prefix.begin(), prefix.end());
    const uint32_t first_frame_offset = static_cast<uint32_t>(result.size());
    uint32_t second_frame_offset = 0;
    Image previous;
    previous.width = animation.header.width;
    previous.height = animation.header.height;
    previous.pixels.resize(static_cast<size_t>(previous.width) * previous.height);
    size_t audio_offset = 0;
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        const Frame &frame = animation.frames[frame_index];
        if(frame.image.width != animation.header.width || frame.image.height != animation.header.height
            || frame.image.pixels.size() != static_cast<size_t>(animation.header.width) * animation.header.height)
            throw std::runtime_error("frame BMP dimensions do not match the header");
        std::vector<uint8_t> encoded_frame(16);
        uint16_t chunk_count = 0;
        bool has_visual_chunk = false;
        for(const ChunkPlan &plan : frame.chunks)
        {
            std::vector<uint8_t> chunk;
            switch(plan.kind)
            {
            case ChunkKind::Postage:
                chunk = encode_postage(frame.image);
                break;
            case ChunkKind::Palette:
                chunk = encode_palette(frame_index == 0 ? nullptr : &previous, frame.image);
                if(chunk.empty())
                    throw std::runtime_error("a palette chunk is requested but the BMP palette is unchanged");
                break;
            case ChunkKind::ByteRun:
                chunk = encode_byte_run(frame.image);
                has_visual_chunk = true;
                break;
            case ChunkKind::Delta:
                chunk = encode_delta(previous, frame.image);
                if(chunk.empty())
                    throw std::runtime_error("frame " + std::to_string(frame_index + 1) + " requests an SS2 chunk but its BMP pixels are unchanged");
                has_visual_chunk = true;
                break;
            case ChunkKind::Copy:
                if((frame.image.pixels.size() & 1) != 0)
                    throw std::runtime_error("type-16 literal chunks require an even pixel count for the game decoder");
                chunk = encode_copy(frame.image);
                has_visual_chunk = true;
                break;
            case ChunkKind::AudioFormat:
                chunk = audio_format_chunk(*animation.audio_format);
                break;
            case ChunkKind::InitialAudio:
                chunk = audio_data_chunk(kInitialAudioChunk, animation.audio, audio_offset, plan.audio_size);
                audio_offset += plan.audio_size;
                break;
            case ChunkKind::Audio:
                chunk = audio_data_chunk(kAudioChunk, animation.audio, audio_offset, plan.audio_size);
                audio_offset += plan.audio_size;
                break;
            case ChunkKind::AudioStop:
                append_chunk_header(chunk, kStopAudioChunk);
                store_u32(chunk, 0, 6);
                break;
            case ChunkKind::DisabledData:
                chunk = encode_delta(previous, frame.image);
                if(chunk.empty())
                    throw std::runtime_error("disabled frame has no authored pixel delta");
                if(frame.image.width == 220 && frame.image.height == 156 && chunk.size() == 30716 && read_u16(chunk, 6) == 151 && read_u16(chunk, 8) == kDisabledDeltaLineSkip
                    && read_u16(chunk, 10) == 1 && read_u16(chunk, 12) == kDisabledDeltaFirstPacket)
                    disable_delta_controls(chunk);
                else
                    std::fill_n(chunk.begin(), 6, 0);
                has_visual_chunk = true;
                break;
            case ChunkKind::RedundantDeltaData:
            {
                const Image *comparison = nullptr;
                for(size_t future_index = frame_index + 1; future_index < animation.frames.size(); ++future_index)
                    if(!images_equal_pixels(animation.frames[future_index].image, frame.image))
                    {
                        comparison = &animation.frames[future_index].image;
                        break;
                    }
                if(comparison == nullptr)
                    throw std::runtime_error("redundant SS2 frame has no distinct future comparison image");
                chunk = encode_delta(*comparison, frame.image);
                if(chunk.empty())
                    throw std::runtime_error("redundant SS2 comparison does not produce a packet");
                has_visual_chunk = true;
                break;
            }
            case ChunkKind::Custom:
            case ChunkKind::CountedCustom:
                chunk = encode_custom(previous, frame, plan.kind == ChunkKind::CountedCustom);
                has_visual_chunk = true;
                break;
            }
            const std::optional<uint8_t> generated_padding = inspect_generated_padding(plan.kind, chunk, previous, frame.image);
            if(plan.alignment_padding && generated_padding)
            {
                if(chunk.empty())
                    throw std::runtime_error("alignment padding is attached to an empty chunk");
                chunk.back() = *plan.alignment_padding;
            }
            encoded_frame.insert(encoded_frame.end(), chunk.begin(), chunk.end());
            ++chunk_count;
        }
        if(frame.mode == FrameMode::Empty && !frame.chunks.empty())
            throw std::runtime_error("an empty frame cannot contain chunks");
        if(frame.mode == FrameMode::Disabled && (frame.chunks.size() != 1 || frame.chunks[0].kind != ChunkKind::DisabledData))
            throw std::runtime_error("a disabled frame must contain exactly one disabled-data chunk");
        if(frame.mode != FrameMode::Disabled && !has_visual_chunk && !images_equal_pixels(previous, frame.image))
            throw std::runtime_error("frame BMP pixels change without a video chunk");
        if(frame_index != 0 && std::none_of(frame.chunks.begin(), frame.chunks.end(), [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::Palette; })
            && !images_equal_palette(previous, frame.image))
            throw std::runtime_error("frame BMP palette changes without a palette chunk");
        store_u32(encoded_frame, 0, static_cast<uint32_t>(encoded_frame.size()));
        store_u16(encoded_frame, 4, kFrameSignature);
        store_u16(encoded_frame, 6, chunk_count);
        result.insert(result.end(), encoded_frame.begin(), encoded_frame.end());
        if(frame_index == 0)
            second_frame_offset = static_cast<uint32_t>(result.size());
        previous = frame.image;
    }
    if(audio_offset != animation.audio.size())
        throw std::runtime_error("audio block schedule does not consume the complete WAV data");
    if(result.size() > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("animation exceeds its 32-bit format limit");
    const int64_t declared_size = static_cast<int64_t>(result.size()) - animation.header.declared_size_adjustment;
    if(declared_size < 0 || declared_size > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("declared file-size adjustment overflows");
    store_u32(result, 0, static_cast<uint32_t>(declared_size));
    store_u16(result, 4, kFlicSignature);
    store_u16(result, 6, static_cast<uint16_t>(animation.frames.size() - 1));
    store_u16(result, 8, animation.header.width);
    store_u16(result, 10, animation.header.height);
    store_u16(result, 12, animation.header.bits_per_pixel);
    store_u16(result, 14, static_cast<uint16_t>(animation.header.flags));
    store_u32(result, 16, animation.header.speed);
    store_u16(result, 20, animation.header.unused);
    store_u32(result, 22, static_cast<uint32_t>(animation.header.create_time));
    store_u32(result, 26, static_cast<uint32_t>(animation.header.create_user));
    store_u32(result, 30, static_cast<uint32_t>(animation.header.update_time));
    store_u32(result, 34, static_cast<uint32_t>(animation.header.update_user));
    store_u16(result, 38, animation.header.aspect_x);
    store_u16(result, 40, animation.header.aspect_y);
    store_u32(result, 80, first_frame_offset);
    store_u32(result, 84, second_frame_offset);
    return result;
}


std::string_view chunk_kind_name(ChunkKind kind)
{
    switch(kind)
    {
    case ChunkKind::Postage:
        return "postage";
    case ChunkKind::Palette:
        return "palette";
    case ChunkKind::ByteRun:
        return "brun";
    case ChunkKind::Delta:
        return "ss2";
    case ChunkKind::Copy:
        return "copy";
    case ChunkKind::Custom:
        return "custom5";
    case ChunkKind::CountedCustom:
        return "custom8";
    case ChunkKind::AudioFormat:
        return "audio-format";
    case ChunkKind::InitialAudio:
        return "audio-initial";
    case ChunkKind::Audio:
        return "audio";
    case ChunkKind::AudioStop:
        return "audio-stop";
    case ChunkKind::DisabledData:
        return "disabled-data";
    case ChunkKind::RedundantDeltaData:
        return "redundant-ss2-data";
    }
    throw std::runtime_error("invalid chunk kind");
}


ChunkKind parse_chunk_kind(std::string_view name)
{
    for(ChunkKind kind : { ChunkKind::Postage, ChunkKind::Palette, ChunkKind::ByteRun, ChunkKind::Delta, ChunkKind::Copy, ChunkKind::Custom, ChunkKind::CountedCustom, ChunkKind::AudioFormat,
            ChunkKind::InitialAudio, ChunkKind::Audio, ChunkKind::AudioStop, ChunkKind::DisabledData, ChunkKind::RedundantDeltaData })
        if(chunk_kind_name(kind) == name)
            return kind;
    throw std::runtime_error("invalid frame chunk class: " + std::string(name));
}


int64_t field_value(const std::array<uint8_t, 866> &data, const FieldSpec &field, size_t index)
{
    const size_t offset = field.offset + field_width(field.type) * index;
    uint32_t value = data[offset];
    if(field_width(field.type) >= 2)
        value |= static_cast<uint32_t>(data[offset + 1]) << 8;
    if(field_width(field.type) == 4)
        value |= static_cast<uint32_t>(data[offset + 2]) << 16 | static_cast<uint32_t>(data[offset + 3]) << 24;
    if(field.type == FieldType::I16)
        return static_cast<int16_t>(value);
    if(field.type == FieldType::I32)
        return static_cast<int32_t>(value);
    return value;
}


void store_field_value(std::array<uint8_t, 866> &data, const FieldSpec &field, size_t index, int64_t value)
{
    const int64_t minimum = field.type == FieldType::I16 ? std::numeric_limits<int16_t>::min() : (field.type == FieldType::I32 ? std::numeric_limits<int32_t>::min() : 0);
    const int64_t maximum =
        field.type == FieldType::U8
            ? std::numeric_limits<uint8_t>::max()
            : (field.type == FieldType::U16 ? std::numeric_limits<uint16_t>::max()
                                            : (field.type == FieldType::I16 ? std::numeric_limits<int16_t>::max()
                                                                            : (field.type == FieldType::I32 ? std::numeric_limits<int32_t>::max() : std::numeric_limits<uint32_t>::max())));
    if(value < minimum || value > maximum)
        throw std::runtime_error("settings value is outside its " + std::string(field_type_name(field.type)) + " range: " + field.name);
    const uint32_t bits = static_cast<uint32_t>(value);
    const size_t offset = field.offset + field_width(field.type) * index;
    data[offset] = static_cast<uint8_t>(bits);
    if(field_width(field.type) >= 2)
        data[offset + 1] = static_cast<uint8_t>(bits >> 8);
    if(field_width(field.type) == 4)
    {
        data[offset + 2] = static_cast<uint8_t>(bits >> 16);
        data[offset + 3] = static_cast<uint8_t>(bits >> 24);
    }
}


void write_quoted(std::ostream &stream, std::string_view value)
{
    stream << std::quoted(std::string(value));
}


std::optional<ChunkKind> video_kind(const Frame &frame)
{
    std::optional<ChunkKind> result;
    for(const ChunkPlan &chunk : frame.chunks)
    {
        if(chunk.kind != ChunkKind::ByteRun && chunk.kind != ChunkKind::Delta && chunk.kind != ChunkKind::Copy && chunk.kind != ChunkKind::Custom && chunk.kind != ChunkKind::CountedCustom)
            continue;
        if(result)
            throw std::runtime_error("frame contains multiple video chunks");
        result = chunk.kind;
    }
    return result;
}


EncodingMetadata analyze_encoding(const Animation &animation)
{
    EncodingMetadata result;
    result.custom_codec = std::any_of(animation.frames.begin(), animation.frames.end(), [](const Frame &frame)
        { return std::any_of(frame.chunks.begin(), frame.chunks.end(), [](const ChunkPlan &chunk) { return chunk.kind == ChunkKind::Custom || chunk.kind == ChunkKind::CountedCustom; }); });
    Animation derived = animation;
    derive_standard_visual_chunks(derived);
    if(result.custom_codec)
    {
        Image previous;
        previous.width = animation.header.width;
        previous.height = animation.header.height;
        previous.pixels.resize(static_cast<size_t>(previous.width) * previous.height);
        for(size_t index = 0; index < animation.frames.size(); ++index)
        {
            const Frame &frame = animation.frames[index];
            const auto kind = video_kind(frame);
            if(kind == ChunkKind::Custom || kind == ChunkKind::CountedCustom)
            {
                bool overflow = false;
                auto standard = index == 0 ? encode_byte_run(frame.image, &overflow) : encode_delta(previous, frame.image, &overflow);
                if(overflow)
                    standard = encode_copy(frame.image);
                const auto area = custom_compression_area(frame.image, standard);
                if(!std::equal(area.begin(), area.begin() + 4, frame.custom_area.begin()))
                {
                    CustomAreaOverride override;
                    override.frame_number = static_cast<uint16_t>(index + 1);
                    std::copy_n(frame.custom_area.begin(), 4, override.area.begin());
                    result.custom_areas.push_back(override);
                }
            }
            previous = frame.image;
        }
        derived.encoding = result;
        derive_custom_visual_chunks(derived);
    }
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        const Frame &frame = animation.frames[frame_index];
        const uint16_t frame_number = static_cast<uint16_t>(frame_index + 1);
        bool exceptional = false;
        for(const ChunkPlan &chunk : frame.chunks)
        {
            if(chunk.kind == ChunkKind::Custom || chunk.kind == ChunkKind::CountedCustom)
            {
                result.custom_codec = true;
            }
            else if(chunk.kind == ChunkKind::DisabledData)
            {
                result.exceptional_frames.push_back({ frame_number, ExceptionalFrameKind::Disabled });
                exceptional = true;
            }
            else if(chunk.kind == ChunkKind::RedundantDeltaData)
            {
                result.exceptional_frames.push_back({ frame_number, ExceptionalFrameKind::RedundantDelta });
                exceptional = true;
            }
            if(chunk.alignment_padding && *chunk.alignment_padding != 0)
                result.padding.push_back({ frame_number, chunk.kind, *chunk.alignment_padding });
        }
        if(exceptional)
            continue;
        const std::optional<ChunkKind> actual_video = video_kind(frame);
        const std::optional<ChunkKind> derived_video = video_kind(derived.frames[frame_index]);
        if(actual_video == derived_video)
            continue;
        if(frame_index == 0 && !actual_video && derived_video && std::all_of(frame.image.pixels.begin(), frame.image.pixels.end(), [](uint8_t pixel) { return pixel == 0; }))
            result.implicit_black_first = true;
        else if(result.custom_codec && actual_video && derived_video)
            result.video_overrides.push_back({ frame_number, *actual_video });
        else
            throw std::runtime_error("frame " + std::to_string(frame_number) + " has a video-codec decision that cannot be represented compactly (actual "
                                     + (actual_video ? std::string(chunk_kind_name(*actual_video)) : std::string("none")) + ", derived "
                                     + (derived_video ? std::string(chunk_kind_name(*derived_video)) : std::string("none")) + ", nonzero pixels "
                                     + std::to_string(std::count_if(frame.image.pixels.begin(), frame.image.pixels.end(), [](uint8_t pixel) { return pixel != 0; })) + ")");
    }
    return result;
}


std::string encode_manifest(const Animation &animation)
{
    validate_component_path(animation.video_path, "video component basename path");
    if(animation.audio_path)
        validate_component_path(*animation.audio_path, "audio component path");
    std::ostringstream output;
    output << "[header]\n";
    output << "width " << animation.header.width << '\n';
    output << "height " << animation.header.height << '\n';
    output << "bits_per_pixel " << animation.header.bits_per_pixel << '\n';
    output << "flags " << animation.header.flags << '\n';
    output << "speed " << animation.header.speed << '\n';
    output << "unused " << animation.header.unused << '\n';
    output << "create_time " << animation.header.create_time << '\n';
    output << "create_user " << animation.header.create_user << '\n';
    output << "update_time " << animation.header.update_time << '\n';
    output << "update_user " << animation.header.update_user << '\n';
    output << "aspect_x " << animation.header.aspect_x << '\n';
    output << "aspect_y " << animation.header.aspect_y << '\n';
    output << "declared_size_adjustment " << animation.header.declared_size_adjustment << '\n';
    output << "frame_count " << animation.header.frame_count << '\n';
    output << "frame1_offset derived\nframe2_offset derived\n";
    output << "\n[prefix]\nkind " << (animation.prefix.settings_kind ? "settings" : "cel") << '\n';
    if(animation.prefix.settings_kind)
    {
        for(size_t index = 0; index < animation.prefix.settings.paths.size(); ++index)
        {
            const PathRecord &path = animation.prefix.settings.paths[index];
            output << "path " << index << ' ' << path.scroller_top << ' ' << path.path_segments.size();
            for(const std::string &segment : path.path_segments)
            {
                output << ' ';
                write_quoted(output, segment);
            }
            output << ' ' << path.wildcard_segments.size();
            for(const std::string &segment : path.wildcard_segments)
            {
                output << ' ';
                write_quoted(output, segment);
            }
            output << '\n';
        }
        for(const FieldSpec &field : settings_fields())
        {
            output << "setting " << field_type_name(field.type) << ' ' << field.name;
            for(size_t index = 0; index < field.count; ++index)
                output << ' ' << field_value(animation.prefix.settings.settings, field, index);
            output << '\n';
        }
        for(size_t index = 0; index < animation.prefix.settings.menu_colors.size(); ++index)
        {
            const auto &color = animation.prefix.settings.menu_colors[index];
            output << "menu_color " << index << ' ' << static_cast<unsigned>(color[0]) << ' ' << static_cast<unsigned>(color[1]) << ' ' << static_cast<unsigned>(color[2]) << '\n';
        }
        output << "ink_strengths";
        for(uint8_t value : animation.prefix.settings.ink_strengths)
            output << ' ' << static_cast<unsigned>(value);
        output << '\n';
    }
    else
    {
        const CelPrefix &cel = animation.prefix.cel;
        output << "center " << cel.center_x << ' ' << cel.center_y << '\n';
        output << "stretch " << cel.stretch_x << ' ' << cel.stretch_y << '\n';
        output << "rotation " << cel.rotation_x << ' ' << cel.rotation_y << ' ' << cel.rotation_z << '\n';
        output << "current_frame " << cel.current_frame << '\n';
        output << "next_frame_offset " << cel.next_frame_offset << '\n';
        output << "transparent_color " << cel.transparent_color << '\n';
    }
    output << "\n[video]\npath ";
    write_quoted(output, animation.video_path);
    output << '\n';
    if(animation.audio_format)
    {
        if(!animation.audio_path)
            throw std::runtime_error("animation audio is missing its component path");
        output << "\n[audio]\npath ";
        write_quoted(output, *animation.audio_path);
        output << '\n';
        if(const std::optional<uint32_t> block_size = analyze_audio_block_size(animation))
            output << "block_size " << *block_size << '\n';
    }
    const EncodingMetadata encoding = analyze_encoding(animation);
    output << "\n[encoding]\ncodec " << (encoding.custom_codec ? "custom" : "standard") << '\n';
    if(encoding.implicit_black_first)
        output << "first_frame implicit-black\n";
    for(const PaddingOverride &padding : encoding.padding)
        output << "padding " << padding.frame_number << ' ' << chunk_kind_name(padding.chunk_kind) << ' ' << static_cast<unsigned>(padding.value) << '\n';
    for(const ExceptionalFrame &frame : encoding.exceptional_frames)
        output << "frame_mode " << frame.number << ' ' << (frame.kind == ExceptionalFrameKind::Disabled ? "disabled" : "redundant-ss2") << '\n';
    for(const CustomAreaOverride &override : encoding.custom_areas)
        output << "custom_area " << override.frame_number << ' ' << override.area[0] << ' ' << override.area[1] << ' ' << override.area[2] << ' ' << override.area[3] << '\n';
    for(const VideoOverride &override : encoding.video_overrides)
        output << "video_codec " << override.frame_number << ' ' << chunk_kind_name(override.kind) << '\n';
    return output.str();
}


std::vector<std::string> tokenize(std::string_view line, uint32_t line_number)
{
    std::istringstream input{ std::string(line) };
    std::vector<std::string> result;
    std::string token;
    while(input >> std::quoted(token))
        result.push_back(token);
    if(!input.eof())
        throw std::runtime_error("malformed quoting on manifest line " + std::to_string(line_number));
    return result;
}


template<typename T>
T parse_integer(std::string_view text, uint32_t line_number)
{
    int64_t signed_value = 0;
    const char *begin = text.data();
    const char *end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, signed_value);
    if(parsed.ec != std::errc{} || parsed.ptr != end || signed_value < static_cast<int64_t>(std::numeric_limits<T>::min()) || signed_value > static_cast<int64_t>(std::numeric_limits<T>::max()))
        throw std::runtime_error("invalid integer on manifest line " + std::to_string(line_number));
    return static_cast<T>(signed_value);
}


uint32_t parse_u32(std::string_view text, uint32_t line_number)
{
    uint32_t value = 0;
    const char *begin = text.data();
    const char *end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, value);
    if(parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("invalid unsigned integer on manifest line " + std::to_string(line_number));
    return value;
}


Animation decode_manifest(const std::string &text, std::string output_name)
{
    Animation result;
    validate_flat_name(output_name, "output filename");
    result.output_name = std::move(output_name);
    enum class Section
    {
        Root,
        Header,
        Prefix,
        Video,
        Audio,
        Encoding,
    };
    Section section = Section::Root;
    std::map<std::string, bool> header_seen;
    for(std::string name : { "width", "height", "bits_per_pixel", "flags", "speed", "unused", "create_time", "create_user", "update_time", "update_user", "aspect_x", "aspect_y",
            "declared_size_adjustment", "frame_count", "frame1_offset", "frame2_offset" })
        header_seen.emplace(std::move(name), false);
    bool prefix_kind_seen = false;
    std::array<bool, 18> paths_seen{};
    const std::vector<FieldSpec> fields = settings_fields();
    std::map<std::string, size_t> field_indices;
    std::vector<bool> fields_seen(fields.size());
    for(size_t index = 0; index < fields.size(); ++index)
        field_indices.emplace(fields[index].name, index);
    std::array<bool, 6> colors_seen{};
    bool strengths_seen = false;
    std::map<std::string, bool> cel_seen;
    for(std::string name : { "center", "stretch", "rotation", "current_frame", "next_frame_offset", "transparent_color" })
        cel_seen.emplace(std::move(name), false);
    bool video_section_seen = false;
    bool video_path_seen = false;
    bool audio_section_seen = false;
    bool audio_path_seen = false;
    bool audio_block_size_seen = false;
    bool encoding_codec_seen = false;
    bool first_frame_seen = false;

    std::istringstream input(text);
    std::string line;
    uint32_t line_number = 0;
    while(std::getline(input, line))
    {
        ++line_number;
        if(!line.empty() && line.back() == '\r')
            throw std::runtime_error("manifest must use LF line endings");
        if(line.empty())
            continue;
        if(line.front() == '[')
        {
            if(line == "[header]")
                section = Section::Header;
            else if(line == "[prefix]")
                section = Section::Prefix;
            else if(line == "[video]")
            {
                if(video_section_seen)
                    throw std::runtime_error("duplicate video section on manifest line " + std::to_string(line_number));
                video_section_seen = true;
                section = Section::Video;
            }
            else if(line == "[audio]")
            {
                if(audio_section_seen)
                    throw std::runtime_error("duplicate audio section on manifest line " + std::to_string(line_number));
                audio_section_seen = true;
                section = Section::Audio;
            }
            else if(line == "[encoding]")
                section = Section::Encoding;
            else
                throw std::runtime_error("unknown manifest section on line " + std::to_string(line_number));
            continue;
        }
        const std::vector<std::string> tokens = tokenize(line, line_number);
        if(tokens.empty())
            continue;
        const auto require_tokens = [&](size_t count)
        {
            if(tokens.size() != count)
                throw std::runtime_error("wrong field count on manifest line " + std::to_string(line_number));
        };
        if(section == Section::Root)
        {
            throw std::runtime_error("manifest fields must belong to a named section on line " + std::to_string(line_number));
        }
        else if(section == Section::Header)
        {
            require_tokens(2);
            auto found = header_seen.find(tokens[0]);
            if(found == header_seen.end() || found->second)
                throw std::runtime_error("unknown or duplicate header field on line " + std::to_string(line_number));
            found->second = true;
            if(tokens[0] == "width")
                result.header.width = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "height")
                result.header.height = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "bits_per_pixel")
                result.header.bits_per_pixel = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "flags")
                result.header.flags = parse_integer<int16_t>(tokens[1], line_number);
            else if(tokens[0] == "speed")
                result.header.speed = parse_u32(tokens[1], line_number);
            else if(tokens[0] == "unused")
                result.header.unused = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "create_time")
                result.header.create_time = parse_integer<int32_t>(tokens[1], line_number);
            else if(tokens[0] == "create_user")
                result.header.create_user = parse_integer<int32_t>(tokens[1], line_number);
            else if(tokens[0] == "update_time")
                result.header.update_time = parse_integer<int32_t>(tokens[1], line_number);
            else if(tokens[0] == "update_user")
                result.header.update_user = parse_integer<int32_t>(tokens[1], line_number);
            else if(tokens[0] == "aspect_x")
                result.header.aspect_x = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "aspect_y")
                result.header.aspect_y = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[0] == "declared_size_adjustment")
                result.header.declared_size_adjustment = parse_integer<int64_t>(tokens[1], line_number);
            else if(tokens[0] == "frame_count")
                result.header.frame_count = parse_integer<uint16_t>(tokens[1], line_number);
            else if(tokens[1] != "derived")
                throw std::runtime_error("frame offsets must be marked derived on manifest line " + std::to_string(line_number));
        }
        else if(section == Section::Prefix)
        {
            if(tokens[0] == "kind")
            {
                require_tokens(2);
                if(prefix_kind_seen || (tokens[1] != "settings" && tokens[1] != "cel"))
                    throw std::runtime_error("invalid or duplicate prefix kind");
                result.prefix.settings_kind = tokens[1] == "settings";
                prefix_kind_seen = true;
            }
            else if(tokens[0] == "path")
            {
                if(tokens.size() < 5)
                    throw std::runtime_error("malformed path record on manifest line " + std::to_string(line_number));
                const uint32_t index = parse_u32(tokens[1], line_number);
                if(index >= paths_seen.size() || paths_seen[index])
                    throw std::runtime_error("invalid or duplicate path record");
                PathRecord &path = result.prefix.settings.paths[index];
                path.scroller_top = parse_integer<int16_t>(tokens[2], line_number);
                size_t position = 3;
                const uint32_t path_count = parse_u32(tokens[position++], line_number);
                if(path_count > tokens.size() - position)
                    throw std::runtime_error("malformed path segments");
                for(uint32_t count = 0; count < path_count; ++count)
                    path.path_segments.push_back(tokens[position++]);
                if(position >= tokens.size())
                    throw std::runtime_error("missing wildcard segment count");
                const uint32_t wildcard_count = parse_u32(tokens[position++], line_number);
                if(wildcard_count != tokens.size() - position)
                    throw std::runtime_error("malformed wildcard segments");
                for(uint32_t count = 0; count < wildcard_count; ++count)
                    path.wildcard_segments.push_back(tokens[position++]);
                paths_seen[index] = true;
            }
            else if(tokens[0] == "setting")
            {
                if(tokens.size() < 4)
                    throw std::runtime_error("malformed settings field");
                const auto found = field_indices.find(tokens[2]);
                if(found == field_indices.end() || fields_seen[found->second])
                    throw std::runtime_error("unknown or duplicate settings field: " + tokens[2]);
                const FieldSpec &field = fields[found->second];
                if(tokens[1] != field_type_name(field.type) || tokens.size() != 3 + field.count)
                    throw std::runtime_error("settings field type or count mismatch: " + field.name);
                for(size_t index = 0; index < field.count; ++index)
                    store_field_value(result.prefix.settings.settings, field, index, parse_integer<int64_t>(tokens[3 + index], line_number));
                fields_seen[found->second] = true;
            }
            else if(tokens[0] == "menu_color")
            {
                require_tokens(5);
                const uint32_t index = parse_u32(tokens[1], line_number);
                if(index >= colors_seen.size() || colors_seen[index])
                    throw std::runtime_error("invalid or duplicate menu color");
                for(size_t component = 0; component < 3; ++component)
                    result.prefix.settings.menu_colors[index][component] = parse_integer<uint8_t>(tokens[2 + component], line_number);
                colors_seen[index] = true;
            }
            else if(tokens[0] == "ink_strengths")
            {
                if(strengths_seen || tokens.size() != 101)
                    throw std::runtime_error("invalid or duplicate ink-strength array");
                for(size_t index = 0; index < 100; ++index)
                    result.prefix.settings.ink_strengths[index] = parse_integer<uint8_t>(tokens[index + 1], line_number);
                strengths_seen = true;
            }
            else
            {
                auto found = cel_seen.find(tokens[0]);
                if(found == cel_seen.end() || found->second)
                    throw std::runtime_error("unknown or duplicate prefix field on line " + std::to_string(line_number));
                found->second = true;
                if(tokens[0] == "center")
                {
                    require_tokens(3);
                    result.prefix.cel.center_x = parse_integer<int16_t>(tokens[1], line_number);
                    result.prefix.cel.center_y = parse_integer<int16_t>(tokens[2], line_number);
                }
                else if(tokens[0] == "stretch")
                {
                    require_tokens(3);
                    result.prefix.cel.stretch_x = parse_integer<int16_t>(tokens[1], line_number);
                    result.prefix.cel.stretch_y = parse_integer<int16_t>(tokens[2], line_number);
                }
                else if(tokens[0] == "rotation")
                {
                    require_tokens(4);
                    result.prefix.cel.rotation_x = parse_integer<int16_t>(tokens[1], line_number);
                    result.prefix.cel.rotation_y = parse_integer<int16_t>(tokens[2], line_number);
                    result.prefix.cel.rotation_z = parse_integer<int16_t>(tokens[3], line_number);
                }
                else
                {
                    require_tokens(2);
                    if(tokens[0] == "current_frame")
                        result.prefix.cel.current_frame = parse_integer<int16_t>(tokens[1], line_number);
                    else if(tokens[0] == "next_frame_offset")
                        result.prefix.cel.next_frame_offset = parse_integer<int32_t>(tokens[1], line_number);
                    else
                        result.prefix.cel.transparent_color = parse_integer<int16_t>(tokens[1], line_number);
                }
            }
        }
        else if(section == Section::Video)
        {
            require_tokens(2);
            if(tokens[0] != "path" || video_path_seen || tokens[1].empty())
                throw std::runtime_error("invalid or duplicate video path on manifest line " + std::to_string(line_number));
            validate_component_path(tokens[1], "video component basename path");
            result.video_path = tokens[1];
            video_path_seen = true;
        }
        else if(section == Section::Audio)
        {
            if(tokens[0] == "path")
            {
                require_tokens(2);
                if(audio_path_seen || tokens[1].empty())
                    throw std::runtime_error("invalid or duplicate audio path on manifest line " + std::to_string(line_number));
                validate_component_path(tokens[1], "audio component path");
                result.audio_path = tokens[1];
                audio_path_seen = true;
            }
            else if(tokens[0] == "block_size")
            {
                require_tokens(2);
                if(audio_block_size_seen)
                    throw std::runtime_error("duplicate audio block-size override");
                result.audio_block_size_override = parse_u32(tokens[1], line_number);
                audio_block_size_seen = true;
            }
            else
            {
                throw std::runtime_error("unknown audio field on line " + std::to_string(line_number));
            }
        }
        else if(tokens[0] == "codec")
        {
            require_tokens(2);
            if(encoding_codec_seen || (tokens[1] != "standard" && tokens[1] != "custom"))
                throw std::runtime_error("invalid or duplicate encoding codec");
            result.encoding.custom_codec = tokens[1] == "custom";
            encoding_codec_seen = true;
        }
        else if(tokens[0] == "first_frame")
        {
            require_tokens(2);
            if(first_frame_seen || tokens[1] != "implicit-black")
                throw std::runtime_error("invalid or duplicate first-frame encoding mode");
            first_frame_seen = true;
            result.encoding.implicit_black_first = true;
        }
        else if(tokens[0] == "padding")
        {
            require_tokens(4);
            const ChunkKind kind = parse_chunk_kind(tokens[2]);
            if(kind != ChunkKind::Postage && kind != ChunkKind::Palette && kind != ChunkKind::ByteRun && kind != ChunkKind::Delta && kind != ChunkKind::Copy)
                throw std::runtime_error("padding override requires a standard visual chunk");
            result.encoding.padding.push_back({ parse_integer<uint16_t>(tokens[1], line_number), kind, parse_integer<uint8_t>(tokens[3], line_number) });
        }
        else if(tokens[0] == "frame_mode")
        {
            require_tokens(3);
            ExceptionalFrameKind kind;
            if(tokens[2] == "disabled")
                kind = ExceptionalFrameKind::Disabled;
            else if(tokens[2] == "redundant-ss2")
                kind = ExceptionalFrameKind::RedundantDelta;
            else
                throw std::runtime_error("unknown exceptional frame mode");
            result.encoding.exceptional_frames.push_back({ parse_integer<uint16_t>(tokens[1], line_number), kind });
        }
        else if(tokens[0] == "custom_area")
        {
            require_tokens(6);
            CustomAreaOverride override;
            override.frame_number = parse_integer<uint16_t>(tokens[1], line_number);
            for(size_t index = 0; index < override.area.size(); ++index)
                override.area[index] = parse_integer<uint16_t>(tokens[index + 2], line_number);
            result.encoding.custom_areas.push_back(override);
        }
        else if(tokens[0] == "video_codec")
        {
            require_tokens(3);
            const ChunkKind kind = parse_chunk_kind(tokens[2]);
            if(kind != ChunkKind::ByteRun && kind != ChunkKind::Delta && kind != ChunkKind::Copy && kind != ChunkKind::Custom && kind != ChunkKind::CountedCustom)
                throw std::runtime_error("video codec override requires an image compression method");
            result.encoding.video_overrides.push_back({ parse_integer<uint16_t>(tokens[1], line_number), kind });
        }
        else
        {
            throw std::runtime_error("unknown encoding field on line " + std::to_string(line_number));
        }
    }
    if(std::any_of(header_seen.begin(), header_seen.end(), [](const auto &field) { return !field.second; }) || !prefix_kind_seen || !video_path_seen || !encoding_codec_seen)
        throw std::runtime_error("manifest is missing required top-level fields");
    if(audio_section_seen && !audio_path_seen)
        throw std::runtime_error("audio section is missing its path");
    if(result.header.frame_count == 0)
        throw std::runtime_error("manifest must declare at least one playback frame");
    result.frames.resize(static_cast<size_t>(result.header.frame_count) + 1);
    result.frames.back().mode = FrameMode::Ring;
    if(result.prefix.settings_kind)
    {
        if(std::any_of(paths_seen.begin(), paths_seen.end(), [](bool value) { return !value; }) || std::any_of(fields_seen.begin(), fields_seen.end(), [](bool value) { return !value; })
            || std::any_of(colors_seen.begin(), colors_seen.end(), [](bool value) { return !value; }) || !strengths_seen)
            throw std::runtime_error("settings prefix is incomplete");
        if(std::any_of(cel_seen.begin(), cel_seen.end(), [](const auto &field) { return field.second; }))
            throw std::runtime_error("settings prefix contains CEL fields");
    }
    else
    {
        if(std::any_of(cel_seen.begin(), cel_seen.end(), [](const auto &field) { return !field.second; }))
            throw std::runtime_error("CEL prefix is incomplete");
        if(std::any_of(paths_seen.begin(), paths_seen.end(), [](bool value) { return value; }) || std::any_of(fields_seen.begin(), fields_seen.end(), [](bool value) { return value; })
            || strengths_seen)
            throw std::runtime_error("CEL prefix contains settings fields");
    }
    std::vector<bool> exceptional_seen(result.frames.size());
    for(const ExceptionalFrame &frame : result.encoding.exceptional_frames)
    {
        if(frame.number == 0 || frame.number >= result.frames.size() || exceptional_seen[frame.number - 1])
            throw std::runtime_error("frame_mode contains an invalid or duplicate frame");
        exceptional_seen[frame.number - 1] = true;
        if(frame.kind == ExceptionalFrameKind::Disabled)
            result.frames[frame.number - 1].mode = FrameMode::Disabled;
    }
    for(size_t index = 0; index < result.encoding.padding.size(); ++index)
    {
        const PaddingOverride &padding = result.encoding.padding[index];
        if(padding.frame_number == 0 || padding.frame_number > result.frames.size())
            throw std::runtime_error("padding override refers to an invalid frame");
        if(std::any_of(result.encoding.padding.begin(), result.encoding.padding.begin() + static_cast<std::ptrdiff_t>(index),
               [&padding](const PaddingOverride &candidate) { return candidate.frame_number == padding.frame_number && candidate.chunk_kind == padding.chunk_kind; }))
            throw std::runtime_error("duplicate padding override");
    }
    if(result.encoding.custom_codec && result.encoding.implicit_black_first)
        throw std::runtime_error("custom codec manifest cannot use implicit-black first-frame mode");
    if(!result.encoding.custom_codec && (!result.encoding.custom_areas.empty() || !result.encoding.video_overrides.empty()))
        throw std::runtime_error("custom encoding overrides require the custom codec");
    std::vector<bool> area_seen(result.frames.size()), video_seen(result.frames.size());
    for(const CustomAreaOverride &override : result.encoding.custom_areas)
    {
        const auto &area = override.area;
        if(override.frame_number == 0 || override.frame_number > result.frames.size() || area[0] == 0 || area[0] > 1024 || area[1] == 0
            || static_cast<uint32_t>(area[2]) + area[0] > result.header.width || static_cast<uint32_t>(area[3]) + area[1] > result.header.height)
            throw std::runtime_error("invalid custom area override");
        if(area_seen[override.frame_number - 1])
            throw std::runtime_error("duplicate custom area override");
        area_seen[override.frame_number - 1] = true;
    }
    for(const VideoOverride &override : result.encoding.video_overrides)
    {
        if(override.frame_number == 0 || override.frame_number > result.frames.size())
            throw std::runtime_error("video codec override refers to an invalid frame");
        if(video_seen[override.frame_number - 1])
            throw std::runtime_error("duplicate video codec override");
        video_seen[override.frame_number - 1] = true;
    }
    return result;
}


void write_new_file(const std::filesystem::path &destination, const std::vector<uint8_t> &data)
{
    if(exists_case_insensitive(destination))
        throw std::runtime_error("destination already exists: " + destination.string());
    std::filesystem::path temporary;
    for(uint32_t index = 0; index < 10000; ++index)
    {
        temporary = destination.parent_path() / (".flc_animation_tool." + std::to_string(index) + ".tmp");
        if(!exists_case_insensitive(temporary))
            break;
        temporary.clear();
    }
    if(temporary.empty())
        throw std::runtime_error("could not allocate a temporary output filename");
    try
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if(!output)
            throw std::runtime_error("could not create temporary output: " + temporary.string());
        if(!data.empty())
            output.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
        output.close();
        if(!output)
            throw std::runtime_error("could not finish temporary output: " + temporary.string());
        if(exists_case_insensitive(destination))
            throw std::runtime_error("destination already exists: " + destination.string());
        std::error_code error;
        std::filesystem::rename(temporary, destination, error);
        if(error)
            throw std::runtime_error("could not publish output: " + destination.string());
    }
    catch(...)
    {
        std::error_code error;
        std::filesystem::remove(temporary, error);
        throw;
    }
}


void write_new_file(const std::filesystem::path &destination, const std::string &data)
{
    write_new_file(destination, std::vector<uint8_t>(data.begin(), data.end()));
}


bool supported_extension(const std::filesystem::path &path)
{
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return extension == ".flc" || extension == ".flz" || extension == ".mov" || extension == ".mvz" || extension == ".rmv";
}


std::string make_bitmap_name(std::string_view component_base, size_t frame_number)
{
    std::ostringstream output;
    output << component_base << '.' << std::setfill('0') << std::setw(kFrameNumberWidth) << frame_number << ".BMP";
    return output.str();
}


std::filesystem::path resolve_manifest_component_path(const std::filesystem::path &manifest_directory, std::string_view configured_path)
{
    const std::filesystem::path normalized = freegag::normalize_host_path(std::filesystem::path(configured_path));
    return normalized.is_absolute() ? normalized : manifest_directory / normalized;
}


void extract_animation(const std::filesystem::path &requested)
{
    const std::filesystem::path source = resolve_input_path(requested, "animation");
    if(!supported_extension(source))
        throw std::runtime_error("supported animation extensions are .FLC, .FLZ, .MOV, .MVZ, and .RMV");
    const std::vector<uint8_t> source_data = read_file(source);
    Animation animation = decode_animation(source_data, source.filename().string());
    restore_authoring_palette_indices(animation, source_data);
    const std::string component_base = source.stem().string();
    validate_flat_name(component_base, "component basename");
    const std::vector<uint32_t> frame_numbers = encoded_frame_numbers(animation);
    assign_bitmap_names(animation, component_base, frame_numbers);

    const std::string manifest_text = encode_manifest(animation);

    {
        Animation reconstructed = decode_manifest(manifest_text, animation.output_name);
        copy_bitmap_component_images(reconstructed, animation, frame_numbers);
        reconstructed.audio_format = animation.audio_format;
        reconstructed.audio = animation.audio;
        apply_encoding_metadata(reconstructed);
        const std::vector<uint8_t> rebuilt = encode_animation(reconstructed);
        if(rebuilt != source_data)
        {
            const auto difference = std::mismatch(rebuilt.begin(), rebuilt.end(), source_data.begin(), source_data.end());
            const size_t offset = static_cast<size_t>(difference.first - rebuilt.begin());
            throw std::runtime_error("animation is not canonically reproducible (first difference at byte " + std::to_string(offset) + ")");
        }
    }

    std::vector<std::filesystem::path> destinations;
    destinations.reserve(animation.frames.size() + 2);
    destinations.emplace_back(animation.output_name + ".manifest");
    for(size_t index = 0; index < animation.frames.size(); ++index)
        destinations.emplace_back(make_bitmap_name(component_base, index + 1));
    if(animation.audio_path)
        destinations.emplace_back(*animation.audio_path);
    for(const std::filesystem::path &destination : destinations)
        if(exists_case_insensitive(destination))
            throw std::runtime_error("destination already exists: " + destination.string());

    for(const Frame &frame : animation.frames)
        if(!frame.bitmap_name.empty())
            write_new_file(frame.bitmap_name, encode_bitmap(frame.image));
    if(animation.audio_format)
        write_new_file(*animation.audio_path, encode_wave(*animation.audio_format, animation.audio));
    write_new_file(animation.output_name + ".manifest", manifest_text);
}


bool pcm_formats_equal(const PcmFormat &left, const PcmFormat &right)
{
    return left.format_tag == right.format_tag && left.channels == right.channels && left.samples_per_second == right.samples_per_second
        && left.average_bytes_per_second == right.average_bytes_per_second && left.block_alignment == right.block_alignment && left.bits_per_sample == right.bits_per_sample
        && left.length_marker == right.length_marker;
}


void build_animation(const std::filesystem::path &requested)
{
    const std::filesystem::path manifest_path = resolve_input_path(requested, "animation manifest");
    const std::string manifest_name = manifest_path.filename().string();
    constexpr std::string_view suffix = ".manifest";
    if(!ends_with_ascii_case_insensitive(manifest_name, suffix) || manifest_name.size() == suffix.size())
        throw std::runtime_error("animation manifest filename must end in .manifest");
    const std::string output_name = manifest_name.substr(0, manifest_name.size() - suffix.size());
    std::ifstream manifest_stream(manifest_path, std::ios::binary);
    if(!manifest_stream)
        throw std::runtime_error("could not open animation manifest");
    std::string manifest_text((std::istreambuf_iterator<char>(manifest_stream)), std::istreambuf_iterator<char>());
    if(manifest_stream.bad())
        throw std::runtime_error("could not read animation manifest");
    Animation animation = decode_manifest(manifest_text, output_name);
    const std::filesystem::path directory = manifest_path.parent_path();
    if(animation.audio_path)
    {
        const std::filesystem::path requested_wave_path = resolve_manifest_component_path(directory, *animation.audio_path);
        std::filesystem::path wave_path;
        if(!freegag::resolve_existing_host_path_case_insensitive(requested_wave_path, &wave_path))
            throw std::runtime_error("could not open WAV component: " + requested_wave_path.string());
        if(!std::filesystem::is_regular_file(wave_path))
            throw std::runtime_error("WAV component is not a regular file: " + wave_path.string());
        auto [wave_format, pcm] = decode_wave(read_file(wave_path));
        animation.audio_format = wave_format;
        animation.audio = std::move(pcm);
    }
    std::vector<std::optional<std::filesystem::path>> component_paths(animation.frames.size());
    std::vector<uint32_t> frame_numbers;
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        const std::string configured_bitmap = make_bitmap_name(animation.video_path, frame_index + 1);
        const std::filesystem::path requested_bitmap_path = resolve_manifest_component_path(directory, configured_bitmap);
        std::filesystem::path resolved;
        if(!freegag::resolve_existing_host_path_case_insensitive(requested_bitmap_path, &resolved))
            continue;
        if(!std::filesystem::is_regular_file(resolved))
            throw std::runtime_error("BMP component is not a regular file: " + resolved.string());
        component_paths[frame_index] = std::move(resolved);
        frame_numbers.push_back(static_cast<uint32_t>(frame_index + 1));
    }
    if(frame_numbers.empty() || frame_numbers.front() != 1)
        throw std::runtime_error("missing first-frame BMP component: " + resolve_manifest_component_path(directory, make_bitmap_name(animation.video_path, 1)).string());
    const size_t assigned_component_count = assign_bitmap_names(animation, animation.video_path, frame_numbers);
    if(assigned_component_count != frame_numbers.size())
        throw std::runtime_error("internal BMP component count mismatch");
    Image active;
    for(size_t frame_index = 0; frame_index < animation.frames.size(); ++frame_index)
    {
        Frame &frame = animation.frames[frame_index];
        if(frame.bitmap_name.empty())
        {
            if(frame_index == 0)
                throw std::runtime_error("internal frame mapping error");
            frame.image = active;
        }
        else
        {
            frame.image = decode_bitmap(read_file(*component_paths[frame_index]), animation.header.width, animation.header.height);
        }
        active = frame.image;
    }
    apply_encoding_metadata(animation);
    const std::vector<uint8_t> output = encode_animation(animation);
    write_new_file(animation.output_name, output);
}


void verify_animation(const std::filesystem::path &requested)
{
    const std::filesystem::path source = resolve_input_path(requested, "animation");
    const std::vector<uint8_t> source_data = read_file(source);
    Animation animation = decode_animation(source_data, source.filename().string());
    restore_authoring_palette_indices(animation, source_data);
    const std::vector<uint32_t> frame_numbers = encoded_frame_numbers(animation);
    Animation reconstructed = decode_manifest(encode_manifest(animation), animation.output_name);
    copy_bitmap_component_images(reconstructed, animation, frame_numbers);
    reconstructed.audio_format = animation.audio_format;
    reconstructed.audio = animation.audio;
    apply_encoding_metadata(reconstructed);
    const std::vector<uint8_t> rebuilt = encode_animation(reconstructed);
    if(rebuilt != source_data)
    {
        const size_t compared_size = std::min(rebuilt.size(), source_data.size());
        const auto difference = std::mismatch(rebuilt.begin(), rebuilt.begin() + static_cast<std::ptrdiff_t>(compared_size), source_data.begin());
        const size_t offset = difference.first == rebuilt.begin() + static_cast<std::ptrdiff_t>(compared_size) ? compared_size : static_cast<size_t>(difference.first - rebuilt.begin());
        const size_t body_begin = std::min(kHeaderSize, compared_size);
        const auto body_difference = std::mismatch(rebuilt.begin() + static_cast<std::ptrdiff_t>(body_begin), rebuilt.begin() + static_cast<std::ptrdiff_t>(compared_size),
            source_data.begin() + static_cast<std::ptrdiff_t>(body_begin));
        const size_t body_offset = body_difference.first == rebuilt.begin() + static_cast<std::ptrdiff_t>(compared_size) ? compared_size : static_cast<size_t>(body_difference.first - rebuilt.begin());
        throw std::runtime_error(source.string() + ": animation is not canonically reproducible (first difference at byte " + std::to_string(offset) + ": rebuilt "
                                 + (offset < rebuilt.size() ? std::to_string(rebuilt[offset]) : std::string("EOF")) + ", source "
                                 + (offset < source_data.size() ? std::to_string(source_data[offset]) : std::string("EOF")) + "; sizes " + std::to_string(rebuilt.size()) + " and "
                                 + std::to_string(source_data.size()) + ", first body difference " + std::to_string(body_offset) + ")");
    }
}


void require_test(bool condition, std::string_view description)
{
    if(!condition)
        throw std::runtime_error("self-test failed: " + std::string(description));
}


void run_self_tests()
{
    require_test(custom_codec::encode_lines(std::vector<uint8_t>(130, 8), 130) == std::vector<uint8_t>({ 63, 8, 63, 8, 4, 8 }), "custom run splitting");
    const std::vector<uint8_t> short_run{ 1, 1, 2, 3 };
    require_test(custom_codec::encode_lines(short_run, 4) == std::vector<uint8_t>({ 2, 1, 0x42, 2, 3 }), "custom implicit run and literal");
    require_test(custom_codec::encode_lines(short_run, 4, std::vector<uint8_t>(4)) == std::vector<uint8_t>({ 1, 0, 0, 0x44, 1, 1, 2, 3 }), "custom delta short-run folding");
    require_test(custom_codec::encode_lines(std::vector<uint8_t>{ 1, 2, 3, 1, 2, 3 }, 6, std::vector<uint8_t>{ 1, 2, 3, 1, 9, 3 }) == std::vector<uint8_t>({ 1, 0, 3, 0x80, 0 }),
        "custom fixed three-pixel reference retains unchanged edges");
    require_test(custom_codec::encode_lines(std::vector<uint8_t>{ 1, 2, 3, 4, 1, 2, 3, 4 }, 8, std::vector<uint8_t>{ 1, 2, 3, 4, 1, 9, 3, 4 }) == std::vector<uint8_t>({ 1, 0, 5, 0xc0, 0, 0x21 }),
        "custom trimmed long reference keeps its opcode and advances its source");
    std::vector<uint8_t> distant_change(400, 7);
    distant_change.back() = 9;
    require_test(custom_codec::encode_lines(distant_change, 400, std::vector<uint8_t>(400, 7)) == std::vector<uint8_t>({ 2, 0, 255, 0x40, 144, 0x41, 9 }), "custom extended skip");
    std::vector<uint8_t> tree_fixture;
    for(uint8_t second : { 100, 50, 150, 50, 150 })
    {
        tree_fixture.push_back(1);
        tree_fixture.push_back(second);
        for(uint8_t value = 3; value <= 31; ++value)
            tree_fixture.push_back(value);
        tree_fixture.push_back(0);
    }
    const auto tree_matches = custom_codec::find_matches(tree_fixture, 160);
    require_test(tree_matches[96].source == 32 && tree_matches[96].count == 31 && tree_matches[128].source == 96 && tree_matches[128].count == 1,
        "custom historical right-child replacement on a left-child full match");
    std::vector<uint8_t> blocks(8 * 129);
    for(size_t index = 0; index < blocks.size(); ++index)
        blocks[index] = static_cast<uint8_t>(index % 8);
    const auto block_matches = custom_codec::find_matches(blocks, 8);
    require_test(block_matches[127 * 8].count == 8 && block_matches[128 * 8].count == 0, "custom dictionary resets every 128 crop rows");

    Image first;
    first.width = 8;
    first.height = 5;
    first.pixels.resize(40);
    for(size_t index = 0; index < first.palette.size(); ++index)
        first.palette[index] = { static_cast<uint8_t>(index), static_cast<uint8_t>(255 - index), static_cast<uint8_t>(index ^ 0x55) };
    for(size_t index = 0; index < first.pixels.size(); ++index)
        first.pixels[index] = static_cast<uint8_t>((index / 5) * 3);
    const std::vector<uint8_t> bitmap = encode_bitmap(first);
    const Image bitmap_decoded = decode_bitmap(bitmap, first.width, first.height);
    require_test(bitmap_decoded.pixels == first.pixels && bitmap_decoded.palette == first.palette, "indexed BMP orientation and palette");

    Image decoded = first;
    std::fill(decoded.pixels.begin(), decoded.pixels.end(), 0);
    const std::vector<uint8_t> byte_run = encode_byte_run(first);
    decode_byte_run(byte_run, 6, byte_run.size(), decoded);
    require_test(decoded.pixels == first.pixels, "byte-run codec");
    Image tiny_black;
    tiny_black.width = 2;
    tiny_black.height = 2;
    tiny_black.pixels.resize(4);
    bool compression_overflow = false;
    require_test(encode_byte_run(tiny_black, &compression_overflow).empty() && compression_overflow, "Animator Pro BRUN-to-COPY budget");
    const std::vector<uint8_t> palette = encode_palette(nullptr, first);
    Image palette_decoded;
    decode_palette(palette, 6, palette.size(), palette_decoded);
    require_test(palette_decoded.palette == first.palette, "palette codec");

    Image second = first;
    second.pixels[0] ^= 1;
    second.pixels[17] ^= 2;
    second.pixels.back() ^= 3;
    const std::vector<uint8_t> delta = encode_delta(first, second);
    decoded = first;
    decode_delta(delta, 6, delta.size(), decoded);
    require_test(decoded.pixels == second.pixels, "SS2 delta codec");
    const std::vector<uint8_t> redundant_delta = encode_delta(second, first);
    decoded = first;
    decode_delta(redundant_delta, 6, redundant_delta.size(), decoded);
    require_test(decoded.pixels == first.pixels, "alternate-comparison redundant SS2");
    Image disabled_previous;
    disabled_previous.width = 220;
    disabled_previous.height = 156;
    disabled_previous.pixels.resize(static_cast<size_t>(disabled_previous.width) * disabled_previous.height);
    Image disabled_current = disabled_previous;
    for(uint32_t y = 3; y <= 153; ++y)
        for(uint32_t x = 82; x < 120; ++x)
            disabled_current.pixels[static_cast<size_t>(y) * disabled_current.width + x] = static_cast<uint8_t>(1 + (y * 41 + x * 17) % 251);
    std::vector<uint8_t> disabled_delta = encode_delta(disabled_previous, disabled_current);
    require_test(read_u16(disabled_delta, 8) == kDisabledDeltaLineSkip && read_u16(disabled_delta, 12) == kDisabledDeltaFirstPacket, "disabled SS2 source controls");
    disable_delta_controls(disabled_delta);
    require_test(std::all_of(disabled_delta.begin(), disabled_delta.begin() + 6, [](uint8_t value) { return value == 0; }) && read_u16(disabled_delta, 8) == 0 && read_u16(disabled_delta, 12) == 0,
        "disabled SS2 cleared controls");
    repair_disabled_delta_controls(disabled_delta);
    Image disabled_decoded = disabled_previous;
    decode_delta(disabled_delta, 6, disabled_delta.size(), disabled_decoded);
    require_test(disabled_decoded.pixels == disabled_current.pixels, "disabled SS2 semantic recovery");
    Image noisy_previous;
    noisy_previous.width = 320;
    noisy_previous.height = 200;
    noisy_previous.pixels.resize(64000);
    Image noisy_current = noisy_previous;
    uint32_t noise = 1;
    for(uint8_t &pixel : noisy_current.pixels)
    {
        noise = noise * 1664525 + 1013904223;
        pixel = static_cast<uint8_t>(noise >> 24);
    }
    require_test(encode_delta(noisy_previous, noisy_current, &compression_overflow).empty() && compression_overflow, "Animator Pro SS2-to-COPY budget");
    const std::vector<uint8_t> copy = encode_copy(first);
    require_test(read_u32(copy, 0) == first.pixels.size() + 4 && copy.size() == first.pixels.size() + 6, "type-16 literal size quirk");
    const std::vector<uint8_t> postage = encode_postage(first);
    validate_postage_stamp(postage, 0, postage.size());

    for(uint16_t channels : { uint16_t(1), uint16_t(2) })
    {
        for(uint16_t bits : { uint16_t(8), uint16_t(16) })
        {
            PcmFormat format{ 1, channels, 11025, static_cast<uint32_t>(11025 * channels * (bits / 8)), static_cast<uint16_t>(channels * (bits / 8)), bits, channels == 1 ? 16u : 18u };
            std::vector<uint8_t> pcm(format.block_alignment * 7, 0x5a);
            const std::vector<uint8_t> wave = encode_wave(format, pcm);
            auto [decoded_format, decoded_pcm] = decode_wave(wave);
            require_test(read_u32(wave, 16) == format.length_marker, "WAV carries the animation format-length marker");
            require_test(pcm_formats_equal(format, decoded_format) && pcm == decoded_pcm, "PCM WAV format");
        }
    }

    Animation audio_animation;
    audio_animation.header.frame_count = 60;
    audio_animation.header.speed = 71;
    audio_animation.audio_format = PcmFormat{ 1, 2, 11025, 44100, 4, 16, 18 };
    audio_animation.audio.resize(384000);
    audio_animation.frames.resize(61);
    derive_audio_chunks(audio_animation);
    require_test(audio_animation.frames[0].chunks.size() == 1 && audio_animation.frames[0].chunks[0].kind == ChunkKind::AudioFormat, "derived audio format placement");
    require_test(audio_animation.frames[1].chunks.size() == 1 && audio_animation.frames[1].chunks[0].kind == ChunkKind::InitialAudio && audio_animation.frames[1].chunks[0].audio_size == 256000,
        "derived initial audio block");
    require_test(audio_animation.frames[47].chunks.size() == 1 && audio_animation.frames[47].chunks[0].kind == ChunkKind::Audio && audio_animation.frames[47].chunks[0].audio_size == 128000,
        "P256MOVI phase-derived audio placement");
    require_test(audio_animation.frames[59].chunks.size() == 1 && audio_animation.frames[59].chunks[0].kind == ChunkKind::AudioStop, "derived audio stop placement");
    audio_animation.audio.resize(300000);
    derive_audio_chunks(audio_animation);
    require_test(audio_animation.frames[47].chunks[0].audio_size == 44000, "derived partial final audio block");

    for(bool counted : { false, true })
    {
        Image custom;
        custom.width = 4;
        custom.height = 1;
        custom.pixels.resize(4);
        std::vector<uint8_t> data;
        for(uint16_t value : { uint16_t(4), uint16_t(1), uint16_t(0), uint16_t(0), uint16_t(4), uint16_t(1), uint16_t(0), uint16_t(0) })
            append_u16(data, value);
        if(counted)
        {
            append_u16(data, 1);
            data.push_back(0);
        }
        data.push_back(0x44);
        data.insert(data.end(), { 1, 2, 3, 4 });
        std::array<uint16_t, 8> area{};
        decode_custom(data, 0, data.size(), custom, counted, &area);
        require_test(custom.pixels == std::vector<uint8_t>({ 1, 2, 3, 4 }), counted ? "counted custom decoder" : "implicit custom decoder");
    }

    Prefix settings_prefix;
    settings_prefix.settings_kind = true;
    settings_prefix.settings.settings[0] = 0x62;
    settings_prefix.settings.settings[1] = 0x03;
    settings_prefix.settings.settings[4] = 3;
    settings_prefix.settings.settings[6] = 10;
    require_test(encode_prefix(settings_prefix).size() == 2778, "settings prefix layout");
    Prefix cel_prefix;
    require_test(encode_prefix(cel_prefix).size() == 72, "CEL prefix layout");
    bool malformed_rejected = false;
    try
    {
        decode_delta(std::vector<uint8_t>{ 1, 0, 1, 0, 0, 127 }, 0, 6, first);
    }
    catch(const std::exception &)
    {
        malformed_rejected = true;
    }
    require_test(malformed_rejected, "malformed SS2 rejection");

    Animation animation;
    animation.output_name = "TEST.FLC";
    animation.video_path = "TEST";
    animation.header.frame_count = 1;
    animation.header.width = first.width;
    animation.header.height = first.height;
    animation.header.bits_per_pixel = 8;
    animation.header.flags = 3;
    animation.header.speed = 40;
    animation.header.aspect_x = 1;
    animation.header.aspect_y = 1;
    animation.prefix = settings_prefix;
    Frame initial;
    initial.bitmap_name = make_bitmap_name("TEST", 1);
    initial.image = first;
    initial.chunks = {
        { ChunkKind::Postage, 0, std::nullopt },
        { ChunkKind::Palette, 0, std::nullopt },
        { ChunkKind::ByteRun, 0, std::nullopt }
    };
    Frame ring;
    ring.mode = FrameMode::Ring;
    ring.bitmap_name = make_bitmap_name("TEST", 2);
    ring.image = first;
    animation.frames = { initial, ring };
    const std::vector<uint8_t> encoded_animation = encode_animation(animation);
    const Animation decoded_animation = decode_animation(encoded_animation, animation.output_name);
    require_test(decoded_animation.frames.size() == 2 && decoded_animation.frames.back().mode == FrameMode::Ring, "ring frame and derived offsets");
    require_test(encode_animation(decoded_animation) == encoded_animation, "complete standard animation roundtrip");
    const std::string manifest = encode_manifest(animation);
    require_test(manifest.find("[frame ") == std::string::npos, "compact manifest has no frame sections");
    require_test(manifest.rfind("[header]\n", 0) == 0, "compact manifest begins with its first section");
    require_test(manifest.find("flc_animation_manifest") == std::string::npos && manifest.find("\noutput ") == std::string::npos, "compact manifest derives its output name");
    require_test(manifest.find("present ") == std::string::npos, "compact manifest derives audio presence");
    require_test(manifest.find("[video]\npath \"TEST\"\n") != std::string::npos, "manifest records its video component basename path");
    require_test(manifest.find("codec standard") != std::string::npos, "compact manifest preserves the codec discriminator");
    require_test(manifest.find("image_frames") == std::string::npos, "compact manifest derives encoded image placement from BMP suffixes");
    Animation manifest_animation = decode_manifest(manifest, animation.output_name);
    require_test(manifest_animation.video_path == "TEST" && !manifest_animation.audio_path, "manifest video path and absent audio path");
    std::string configured_paths_manifest = manifest;
    const size_t local_video_path = configured_paths_manifest.find("path \"TEST\"");
    require_test(local_video_path != std::string::npos, "local video path field location");
    configured_paths_manifest.replace(local_video_path, std::string_view("path \"TEST\"").size(), "path \"../frames/ZAR1234\"");
    const size_t configured_encoding = configured_paths_manifest.find("\n[encoding]\n");
    require_test(configured_encoding != std::string::npos, "configured path encoding section location");
    configured_paths_manifest.insert(configured_encoding, "\n[audio]\npath \"/audio/ASDF.WAV\"\n");
    const Animation configured_paths = decode_manifest(configured_paths_manifest, animation.output_name);
    require_test(configured_paths.video_path == "../frames/ZAR1234" && configured_paths.audio_path == "/audio/ASDF.WAV", "relative video and absolute audio component paths");
    copy_bitmap_component_images(manifest_animation, animation, encoded_frame_numbers(animation));
    apply_encoding_metadata(manifest_animation);
    require_test(encode_animation(manifest_animation) == encoded_animation, "compact manifest roundtrip");
    require_test(make_bitmap_name("ASDF", 123) == "ASDF.0123.BMP", "fixed-width frame BMP naming");

    Animation custom_animation = animation;
    custom_animation.encoding.custom_codec = true;
    custom_animation.frames.back().image = second;
    custom_animation.encoding.video_overrides = {
        { 1, ChunkKind::Custom        },
        { 2, ChunkKind::CountedCustom }
    };
    custom_animation.encoding.custom_areas = {
        { 2, { 2, 1, 0, 0 } }
    };
    apply_encoding_metadata(custom_animation);
    const auto custom_bytes = encode_animation(custom_animation);
    const auto custom_decoded = decode_animation(custom_bytes, "TEST.FLZ");
    require_test(images_equal(custom_decoded.frames.front().image, first) && images_equal(custom_decoded.frames.back().image, second), "custom frame encoding and edited crop expansion");
    auto custom_manifest = decode_manifest(encode_manifest(custom_decoded), "TEST.FLZ");
    copy_bitmap_component_images(custom_manifest, custom_decoded, encoded_frame_numbers(custom_decoded));
    apply_encoding_metadata(custom_manifest);
    require_test(encode_animation(custom_manifest) == custom_bytes, "custom codecs and area metadata roundtrip");
    for(const std::string &invalid : { "custom_area 0 2 1 0 0\n", "custom_area 1 1025 1 0 0\n", "custom_area 1 2 1 65535 0\n", "video_codec 1 palette\n" })
    {
        bool rejected = false;
        try
        {
            decode_manifest(encode_manifest(custom_decoded) + invalid, "TEST.FLZ");
        }
        catch(const std::exception &)
        {
            rejected = true;
        }
        require_test(rejected, "malformed custom encoding metadata rejection");
    }

    Animation interleaved_animation;
    interleaved_animation.header.frame_count = 4;
    interleaved_animation.audio_format = PcmFormat{ 1, 2, 11025, 44100, 4, 16, 18 };
    interleaved_animation.frames.resize(5);
    interleaved_animation.frames[0].image = first;
    interleaved_animation.frames[0].chunks = { { ChunkKind::ByteRun }, { ChunkKind::AudioFormat } };
    interleaved_animation.frames[1].image = first;
    interleaved_animation.frames[1].chunks = { { ChunkKind::InitialAudio } };
    interleaved_animation.frames[2].image = second;
    interleaved_animation.frames[2].chunks = { { ChunkKind::Delta } };
    interleaved_animation.frames[3].image = second;
    interleaved_animation.frames[3].chunks = { { ChunkKind::Audio } };
    interleaved_animation.frames[4].image = first;
    interleaved_animation.frames[4].chunks = { { ChunkKind::Delta } };
    interleaved_animation.frames[3].chunks = { { ChunkKind::Delta }, { ChunkKind::Audio } };
    const std::vector<uint32_t> interleaved_frame_numbers = encoded_frame_numbers(interleaved_animation);
    require_test(interleaved_frame_numbers == std::vector<uint32_t>({ 1, 3, 4, 5 }), "encoded image-frame detection");
    require_test(assign_bitmap_names(interleaved_animation, "TEST", interleaved_frame_numbers) == 4, "encoded-image BMP count");
    require_test(interleaved_animation.frames[0].bitmap_name == "TEST.0001.BMP" && interleaved_animation.frames[1].bitmap_name.empty() && interleaved_animation.frames[2].bitmap_name == "TEST.0003.BMP"
                     && interleaved_animation.frames[3].bitmap_name == "TEST.0004.BMP" && interleaved_animation.frames[4].bitmap_name == "TEST.0005.BMP",
        "physical encoded-image BMP numbering");
    Animation expanded_interleaved;
    expanded_interleaved.frames.resize(interleaved_animation.frames.size());
    copy_bitmap_component_images(expanded_interleaved, interleaved_animation, interleaved_frame_numbers);
    require_test(images_equal(expanded_interleaved.frames[1].image, first) && images_equal(expanded_interleaved.frames[3].image, second), "non-image container-frame expansion");

    std::string missing_codec_manifest = manifest;
    const size_t encoding_position = missing_codec_manifest.find("\n[encoding]\ncodec standard\n");
    require_test(encoding_position != std::string::npos, "standard codec field location");
    missing_codec_manifest.erase(encoding_position);
    bool missing_codec_rejected = false;
    try
    {
        decode_manifest(missing_codec_manifest, animation.output_name);
    }
    catch(const std::exception &)
    {
        missing_codec_rejected = true;
    }
    require_test(missing_codec_rejected, "missing codec rejection");

    bool unsafe_rejected = false;
    try
    {
        validate_flat_name("../bad.bmp", "test filename");
    }
    catch(const std::exception &)
    {
        unsafe_rejected = true;
    }
    require_test(unsafe_rejected, "unsafe component path rejection");
}


int run(int argc, char **argv)
{
    if(argc == 2 && std::string_view(argv[1]) == "self-test")
    {
        run_self_tests();
        return 0;
    }
    if(argc != 3)
    {
        std::cerr << "Usage:\n  flc_animation_tool extract <animation>\n  flc_animation_tool build <animation.manifest>\n  flc_animation_tool verify <animation>\n";
        return 1;
    }
    const std::string_view command = argv[1];
    if(command == "extract")
        extract_animation(argv[2]);
    else if(command == "build")
        build_animation(argv[2]);
    else if(command == "verify")
        verify_animation(argv[2]);
    else
        throw std::runtime_error("unknown command: " + std::string(command));
    return 0;
}

}

int main(int argc, char **argv)
{
    try
    {
        return flc_animation_tool::run(argc, argv);
    }
    catch(const std::exception &error)
    {
        std::cerr << "flc_animation_tool: " << error.what() << '\n';
        return 1;
    }
}
