#pragma once

#include <optional>
#include <string>
#include <string_view>
#include "runtime_types.h"



namespace freegag
{

int32_t select_bounded_random_value(int32_t minimum, int32_t maximum);
void begin_script_text_document(std::string &buffer);
void end_script_text_document(std::string &buffer);
void append_script_text_property(std::string &buffer, uint32_t property, std::string_view value = {});
void end_script_text_statement(std::string &buffer);
void append_script_text_scope(std::string &buffer, uint32_t scope);
void append_script_text_preload_directive(std::string &buffer, uint32_t scope);
void append_script_text_scoped_tokens(std::string &buffer, uint32_t scope, std::string_view text);
void append_script_text_delimiter(std::string &buffer, std::string_view text, char delimiter);
void append_script_text_integer(std::string &buffer, uint32_t value, char delimiter);
std::optional<std::string> find_script_property_value(std::string_view property_name, std::string_view text, uint32_t start_offset = 0);
std::optional<uint32_t> find_script_section(std::string_view section_name, std::string_view text);
int32_t parse_path_numeric_identifier(std::string_view path);
uint32_t parse_script_property_code(ScriptParserState *parser);
uint32_t parse_script_scope_code(ScriptParserState *parser);
uint32_t parse_script_opcode(ScriptParserState *parser);
std::optional<std::string> extract_script_property_name(ScriptParserState *parser);
std::optional<std::string> extract_script_scope_name(ScriptParserState *parser);
std::optional<std::string> extract_script_parenthesized_text(ScriptParserState *parser);
int find_whitespace_token_index(std::string_view text, std::string_view token);
std::optional<std::string> extract_script_token(ScriptParserState *parser);
ScriptValue parse_script_typed_value(ScriptParserState *parser);
uint32_t evaluate_runtime_boolean_expression(ScriptParserState *parser, bool allow_initial_group);
bool evaluate_runtime_condition_by_identity(void *identity);
void append_natural_mouse_image_flag(std::string &buffer, uint32_t flags);
void serialize_image_flag_overrides(std::string &buffer, uint32_t flags);
std::optional<ScriptValue> parse_script_parameter_token(std::string_view text, int32_t token_index, ScriptValueType expected_type);
std::optional<ScriptValue> evaluate_script_parameter(ScriptParserState *parser, std::string_view name, ScriptValueType expected_type);
int32_t parse_script_integer_expression(ScriptParserState *parser);
std::optional<std::string> parse_script_value_token(ScriptParserState *parser);
uint32_t parse_image_flag(ScriptParserState *parser);
bool parse_runtime_tree_command_target(ScriptParserState *parser, std::string &resource_name, std::string &tree_name, uint32_t *flags);
int32_t parse_script_integer_literal(ScriptParserState *parser);
std::string_view runtime_tree_command_name(uint32_t command);
ScriptObjectState *create_script_object_state(std::string_view name);
uint32_t parse_script_object_state(ScriptParserState *parser);
ScriptObjectState *find_script_object_by_identity(void *identity);
int32_t query_or_create_script_object_field(std::string_view object_name, std::string_view field_name, ScriptValue &value);
int32_t get_script_object_integer(std::string_view object_name, std::string_view field_name);
std::optional<std::string> get_script_object_string(std::string_view object_name, std::string_view field_name);
int32_t add_script_object_integer(std::string_view object_name, std::string_view field_name, int32_t delta);
bool compare_script_object_field(std::string_view object_name, std::string_view field_name, const ScriptValue &value);
bool has_script_object_field(std::string_view object_name, std::string_view field_name);
void destroy_script_object_states();
bool remove_runtime_visual_object(void *identity);
void destroy_runtime_visual_objects();
uint32_t apply_runtime_tree_image_flags(ScriptParserState *parser);
uint32_t parse_script_file_value(ScriptParserState *parser, std::string &value, std::string *serialized_value);
uint32_t create_or_update_runtime_fixed_name_node(ScriptParserState *parser);
RuntimeFixedNameListNode *find_runtime_fixed_name_list_node(std::string_view name);
void destroy_runtime_fixed_name_list_nodes();
RuntimeTreeNode *update_conditional_runtime_tree(ScriptParserState *parser);
RuntimeTreeNode *create_conditional_runtime_tree(ScriptParserState *parser);
ScriptObjectState *find_script_object_by_name(std::string_view name);
ScriptObjectState *resolve_state_field_reference(std::string_view object_name, std::string_view field_name, const ScriptValue &value);
std::string_view file_name_from_logical_path(std::string_view path);

}
