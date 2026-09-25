#include <iostream>
#include <string>
#include "runtime_tree.h"
#include "script.h"



namespace freegag
{

uint32_t runtime_milliseconds()
{
    return 1;
}


RuntimeTreeNode *create_runtime_tree_node(RuntimeGenericResourceNode *, void *, std::string_view, std::string_view)
{
    return nullptr;
}


RuntimeTreeNode *destroy_runtime_tree_node(void *, void *)
{
    return nullptr;
}


RuntimeVisualObject *find_runtime_visual_object(std::string_view)
{
    return nullptr;
}


RuntimeGenericResourceNode *find_or_load_runtime_generic_resource(std::string_view)
{
    return nullptr;
}


RuntimeTreeLink84 *find_global_runtime_tree_link_0084_by_name(std::string_view)
{
    return nullptr;
}


void *find_runtime_tree_descendant_identity_by_name(void *, std::string_view)
{
    return nullptr;
}


bool script_object_container_state_matches_by_name(std::string_view)
{
    return false;
}


RuntimeTreePrimaryResourceLink *find_global_runtime_tree_primary_resource_link_by_name(std::string_view)
{
    return nullptr;
}


bool test_missing_and_empty_text()
{
    ScriptParserState missing{};
    missing.text = ";";
    if(parse_script_value_token(&missing))
        return false;

    ScriptParserState empty{};
    empty.text = "()";
    const auto value = extract_script_parenthesized_text(&empty);

    return value && value->empty() && empty.cursor == 2;
}


bool test_long_tokens_and_sections()
{
    const std::string token(2048, 'X');
    const std::string source = "[LONG]\r\nvalue=" + token + ";";
    ScriptParserState parser{};
    parser.text = std::string_view(source).substr(source.find("value="));
    const auto parsed = extract_script_property_name(&parser);
    const auto value = parse_script_value_token(&parser);
    const auto section = find_script_section("LONG", source);
    const auto property = find_script_property_value("value", source, section.value_or(0));

    return parsed == "value" && value == token && property == token && section == 6;
}


bool test_substitution_and_typed_values()
{
    std::string creation_text = "first replacement";
    std::string scratch_text = "FIRST NAME";
    ScriptParserState substitution{};
    substitution.creation_text = &creation_text;
    substitution.scratch_text = &scratch_text;
    substitution.text = "PARAM NAME;";
    if(parse_script_value_token(&substitution) != "replacement")
        return false;

    ScriptParserState integer{};
    integer.text = "1234;";
    if(parse_script_typed_value(&integer) != ScriptValue(int32_t{ 1234 }))
        return false;

    ScriptParserState boolean{};
    boolean.text = "ON;";
    if(parse_script_typed_value(&boolean) != ScriptValue(SCRIPT_BOOLEAN_TRUE))
        return false;

    ScriptParserState string{};
    string.text = "semantic_text;";

    return parse_script_typed_value(&string) == ScriptValue(std::string("semantic_text"));
}


bool test_parser_context_views()
{
    RuntimeTreeParserContext context{};
    context.name = "SECTION";
    context.creation_text = "first";
    context.scratch_text = "VALUE";
    context.parser.name = context.name;
    context.parser.creation_text = &context.creation_text;
    context.parser.scratch_text = &context.scratch_text;

    ScriptParserState copy = context.parser;
    context.creation_text = std::string(512, 'C');
    context.scratch_text = "UPDATED";

    return copy.name == "SECTION" && copy.creation_text == &context.creation_text && copy.scratch_text == &context.scratch_text && copy.creation_text->size() == 512 && *copy.scratch_text == "UPDATED";
}


bool test_dynamic_serialization()
{
    std::string serialized;
    begin_script_text_document(serialized);
    for(uint32_t index = 0; index < 5000; ++index)
    {
        append_script_text_property(serialized, 1, std::string(32, 'A'));
        end_script_text_statement(serialized);
    }
    end_script_text_document(serialized);

    return serialized.size() > 0x10000 && serialized.starts_with("[CFG]\r\n\r\nobject=AAAAAAAA") && serialized.ends_with("\r\n[END]");
}

}


int main()
{
    if(!freegag::test_missing_and_empty_text() || !freegag::test_long_tokens_and_sections() || !freegag::test_substitution_and_typed_values() || !freegag::test_parser_context_views()
        || !freegag::test_dynamic_serialization())
    {
        std::cerr << "script parser string migration test failed\n";
        return 1;
    }

    return 0;
}
