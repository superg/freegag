#include "script.h"
#include <charconv>
#include "runtime_internal.h"



namespace freegag
{

int32_t select_bounded_random_value(int32_t minimum, int32_t maximum)
{
    if(!script_random_seeded)
    {
        std::srand(runtime_milliseconds());
        script_random_seeded = true;
    }
    if(minimum < -10000)
        minimum = -10000;
    if(maximum > 10000)
        maximum = 10000;
    if(maximum <= minimum)
        return minimum;

    return minimum + std::rand() % (maximum - minimum);
}


void begin_script_text_document(std::string &buffer)
{
    buffer += "[CFG]\r\n\r\n";
}


void end_script_text_document(std::string &buffer)
{
    buffer += "\r\n[END]";
}


void append_script_text_property(std::string &buffer, uint32_t property, std::string_view value)
{
    std::string_view name;
    switch(property)
    {
    case 0x01:
        name = "object";
        break;

    case 0x03:
        name = "event";
        break;

    case 0x04:
        name = "mouse";
        break;

    case 0x07:
        name = "command";
        break;

    case 0x08:
        name = "list";
        break;

    case 0x0b:
        name = "fademask";
        break;

    case 0x0c:
        name = "load";
        break;

    case 0x0d:
        name = "source";
        break;

    case 0x0e:
        name = "section";
        break;

    case 0x0f:
        name = "time";
        break;

    case 0x10:
        name = "font";
        break;

    case 0x20:
        name = "language";
        break;

    case 0x40:
        name = "inventory";
        break;

    case 0x50:
        name = "flags";
        break;

    case 0x60:
        name = "try";
        break;

    case 0x70:
        name = "catch";
        break;

    case 0x80:
        name = "volume";
        break;

    case 0x90:
        name = "exception";
        break;

    case 0xa0:
        name = "drivespeed";
        break;

    case 0xb0:
        name = "exfiles";
        break;

    default:
        return;
    }
    buffer += name;
    buffer += '=';
    if(!value.empty())
    {
        buffer += value;
        buffer += ' ';
    }
}


void end_script_text_statement(std::string &buffer)
{
    if(!buffer.empty() && buffer.back() == ' ')
        buffer.pop_back();
    buffer += ";\r\n";
}

// Shared helper for the slash-scope emitters.
static void append_script_text_scope_name(std::string &buffer, std::string_view name)
{
    buffer += '/';
    buffer += name;
    buffer += ':';
}


void append_script_text_scope(std::string &buffer, uint32_t scope)
{
    switch(scope)
    {
    case SCRIPT_SCOPE_FILE:
        append_script_text_scope_name(buffer, "FILE");
        return;
    case SCRIPT_SCOPE_ZONE:
        append_script_text_scope_name(buffer, "ZONE");
        return;
    case SCRIPT_SCOPE_POSITION:
        append_script_text_scope_name(buffer, "POS");
        return;
    case SCRIPT_SCOPE_COMMAND:
        append_script_text_scope_name(buffer, "COMM");
        return;
    case SCRIPT_SCOPE_MOUSE:
        append_script_text_scope_name(buffer, "MOUSE");
        return;
    case SCRIPT_SCOPE_ALTERNATE_MOUSE:
        append_script_text_scope_name(buffer, "AMOUSE");
        return;
    case SCRIPT_SCOPE_FLAGS:
        append_script_text_scope_name(buffer, "F");
        return;
    case SCRIPT_SCOPE_GLOBAL:
        append_script_text_scope_name(buffer, "GLOBAL");
        return;
    default:
        return;
    }
}


void append_script_text_preload_directive(std::string &buffer, uint32_t scope)
{
    if(scope == SCRIPT_SCOPE_PRELOAD)
        append_script_text_scope_name(buffer, "PRELOAD");
}


void append_script_text_scoped_tokens(std::string &buffer, uint32_t scope, std::string_view text)
{
    if(text.empty())
        return;

    size_t offset = 0;
    do
    {
        std::string token;
        while(offset < text.size() && text[offset] != ':' && text[offset] != ' ')
        {
            token += text[offset];
            ++offset;
        }
        if(!token.empty())
        {
            append_script_text_scope(buffer, scope);
            if(offset < text.size() && text[offset] == ' ')
            {
                ++offset;
                append_script_text_delimiter(buffer, token, ' ');
            }
            else if(offset < text.size() && text[offset] == ':')
            {
                ++offset;
                append_script_text_delimiter(buffer, token, ':');
                token.clear();
                while(offset < text.size() && text[offset] > '/' && text[offset] < ':')
                {
                    token += text[offset];
                    ++offset;
                }
                if(!token.empty())
                {
                    if(offset < text.size())
                        ++offset;
                    append_script_text_delimiter(buffer, token, ' ');
                }
            }
        }
    } while(offset < text.size());
}


void append_script_text_delimiter(std::string &buffer, std::string_view text, char delimiter)
{
    buffer += text;
    buffer += delimiter;
}


void append_script_text_integer(std::string &buffer, uint32_t value, char delimiter)
{
    char digits[32];
    const auto [end, error] = std::to_chars(std::begin(digits), std::end(digits), (int32_t)value);
    if(error == std::errc())
        buffer.append(digits, end);
    buffer += delimiter;
}


std::optional<std::string> find_script_property_value(std::string_view property_name, std::string_view text, uint32_t start_offset)
{
    size_t offset = start_offset;
    while(true)
    {
        if(offset < text.size())
        {
            while(text[offset] != '[' && text[offset] != '=')
            {
                ++offset;
                if(offset >= text.size())
                    return std::nullopt;
            }

            if(text[offset] != '[')
            {
                if(offset != 0)
                {
                    while(true)
                    {
                        const char preceding = text[offset - 1];
                        if(preceding == ']' || preceding == '\n' || preceding == '\r' || preceding == ' ' || preceding == ';')
                            break;
                        --offset;
                        if(offset == 0)
                            break;
                    }
                }

                const size_t candidate_start = offset;
                while(text[offset] != '=')
                    ++offset;
                const std::string_view candidate = text.substr(candidate_start, offset - candidate_start);
                ++offset;
                if(candidate == property_name)
                {
                    const size_t value_start = offset;
                    while(offset < text.size())
                    {
                        const char character = text[offset];
                        if(character == '[' || character == ':' || character == ';' || character == ' ' || character == '\r')
                            break;
                        ++offset;
                    }

                    return std::string(text.substr(value_start, offset - value_start));
                }
            }
        }

        if(offset >= text.size() || text[offset] == '[')
            return std::nullopt;
    }
}


std::optional<uint32_t> find_script_section(std::string_view section_name, std::string_view text)
{
    size_t position = 0;
    while((position = text.find('[', position)) != std::string_view::npos)
    {
        const size_t closing = text.find(']', position + 1);
        if(closing == std::string_view::npos)
            return std::nullopt;
        if(text.substr(position + 1, closing - position - 1) == section_name)
            return (uint32_t)(closing + 1);
        position = closing + 1;
    }

    return std::nullopt;
}


int32_t parse_path_numeric_identifier(std::string_view path)
{
    int32_t result = -1;
    for(const char character : path)
    {
        if(character >= '0' && character <= '9')
        {
            if(result == -1)
                result = character - '0';
            else
                result = character - '0' + result * 10;
        }
    }

    return result;
}


std::optional<std::string> extract_script_property_name(ScriptParserState *parser)
{
    if(parser == nullptr)
        return std::nullopt;

    const size_t text_length = parser->text.size();
    uint32_t token_start = parser->cursor;
    for(uint32_t offset = parser->cursor; offset < text_length; ++offset)
    {
        switch(parser->text[offset])
        {
        case '\t':
        case '\n':
        case '\r':
        case ' ':
        case '(':
        case ')':
        case ',':
        case '/':
        case ':':
        case ';':
            token_start = offset + 1;
            break;

        case '=':
        {
            const uint32_t name_start = token_start;
            while(token_start < text_length && parser->text[token_start] != '=')
                ++token_start;
            parser->cursor = token_start + 1;

            return std::string(parser->text.substr(name_start, token_start - name_start));
        }
        case '[':
            return std::nullopt;
        default:
            break;
        }
    }

    return std::nullopt;
}


std::optional<std::string> extract_script_scope_name(ScriptParserState *parser)
{
    if(parser == nullptr)
        return std::nullopt;

    uint32_t offset = parser->cursor;
    while(offset < parser->text.size())
    {
        const char character = parser->text[offset];
        if(character == '/')
            break;
        if(character == ';' || character == '[')
            return std::nullopt;
        ++offset;
    }
    if(offset >= parser->text.size())
        return std::nullopt;

    std::string name;
    while(++offset < parser->text.size())
    {
        const char character = parser->text[offset];
        switch(character)
        {
        case '\t':
        case '\n':
        case '\r':
        case ' ':
        case '(':
        case ',':
        case '/':
        case ':':
        case ';':
        case '[':
            parser->cursor = offset;
            return name;
        default:
            name += character;
            break;
        }
    }
    parser->cursor = offset;

    return name;
}


std::optional<std::string> extract_script_parenthesized_text(ScriptParserState *parser)
{
    if(parser == nullptr || parser->cursor >= parser->text.size() || parser->text[parser->cursor] != '(')
        return std::nullopt;

    std::string text;
    uint32_t offset = parser->cursor;
    while(offset + 1 < parser->text.size() && parser->text[offset + 1] != ')')
    {
        const char character = parser->text[offset + 1];
        if(character == '[')
            return std::nullopt;
        text += character;
        ++offset;
    }
    if(offset + 1 >= parser->text.size())
        return std::nullopt;
    parser->cursor = offset + 2;

    return text;
}


int find_whitespace_token_index(std::string_view text, std::string_view token)
{
    int token_index = -1;
    size_t text_offset = 0;
    while(text_offset < text.size())
    {
        while(text_offset < text.size() && (text[text_offset] == '\t' || text[text_offset] == '\n' || text[text_offset] == '\r' || text[text_offset] == ' '))
            ++text_offset;
        if(text_offset >= text.size())
            return token.empty() ? token_index + 1 : -1;

        ++token_index;
        const size_t candidate_start = text_offset;
        while(text_offset < text.size() && text[text_offset] != '\t' && text[text_offset] != '\n' && text[text_offset] != '\r' && text[text_offset] != ' ')
            ++text_offset;
        if(text.substr(candidate_start, text_offset - candidate_start) == token)
            return token_index;
    }

    return -1;
}


std::optional<std::string> extract_script_token(ScriptParserState *parser)
{
    if(parser == nullptr)
        return std::nullopt;

    uint32_t offset = parser->cursor;
    while(true)
    {
        if(offset >= parser->text.size())
            return std::nullopt;
        switch(parser->text[offset])
        {
        case '(':
        {
            if(parser->text.size() - 1 <= offset)
                return std::nullopt;
            char character;
            do
            {
                character = parser->text[offset + 1];
                ++offset;
                if(offset >= parser->text.size())
                    break;
                if(character == ')')
                    break;
            } while(character != '[');
            if(character != ')')
                return std::nullopt;
        }
            [[fallthrough]];
        case '\t':
        case '\n':
        case '\r':
        case ' ':
        case ',':
        case ':':
            ++offset;
            break;

        case '/':
        case ';':
        case '[':
            return std::nullopt;
        default:
        {
            std::string token;
            while(offset < parser->text.size())
            {
                const char character = parser->text[offset];
                switch(character)
                {
                case '\t':
                case '\n':
                case '\r':
                case ' ':
                case '(':
                case ',':
                case '/':
                case ':':
                case ';':
                case '[':
                    parser->cursor = offset;
                    return token;
                default:
                    token += character;
                    ++offset;
                    break;
                }
            }
            parser->cursor = offset;
            return token;
        }
        }
    }
}


ScriptValue parse_script_typed_value(ScriptParserState *parser)
{
    const uint32_t saved_cursor = parser->cursor;
    const int32_t integer_value = parse_script_integer_expression(parser);
    if(integer_value != SCRIPT_INTEGER_INVALID)
        return integer_value;

    parser->cursor = saved_cursor;
    const uint32_t flag = parse_image_flag(parser);
    if(flag != 0)
        return (ScriptBooleanValue)flag;

    parser->cursor = saved_cursor;
    if(const std::optional<std::string> value = parse_script_value_token(parser))
        return *value;

    return std::monostate();
}


uint32_t evaluate_runtime_boolean_expression(ScriptParserState *parser, bool allow_initial_group)
{
    if(parser == nullptr)
        return SCRIPT_INTEGER_INVALID;

    uint32_t result = SCRIPT_INTEGER_INVALID;
    bool combine_with_and = false;
    while(parser->cursor < parser->text.size())
    {
        std::string token;
        bool token_started = false;
        bool grouped_value_ready = false;
        uint32_t grouped_value = SCRIPT_INTEGER_INVALID;

        while(parser->cursor < parser->text.size())
        {
            const char character = parser->text[parser->cursor];
            switch(character)
            {
            case '\t':
            case '\n':
            case '\r':
            case ' ':
            case ',':
            case ':':
                if(token_started)
                    goto evaluate_token;
                ++parser->cursor;
                break;

            case '(':
                if(token_started)
                    goto evaluate_token;
                ++parser->cursor;
                if(allow_initial_group)
                {
                    allow_initial_group = false;
                    break;
                }
                grouped_value = evaluate_runtime_boolean_expression(parser, false);
                if(grouped_value == SCRIPT_INTEGER_INVALID)
                    return result;
                grouped_value_ready = true;
                goto apply_value;
            case ')':
                if(token_started)
                    goto evaluate_token;
                ++parser->cursor;
                return result;
            case '/':
            case ';':
            case '[':
                return SCRIPT_INTEGER_INVALID;
            default:
                token_started = true;
                token += character;
                ++parser->cursor;
                break;
            }
        }
        return SCRIPT_INTEGER_INVALID;

evaluate_token:
        if(token == "AND")
        {
            combine_with_and = true;
            continue;
        }

        if(token == "ON")
        {
            grouped_value = 1;
        }
        else if(token == "OFF")
        {
            grouped_value = 0;
        }
        else if(token == "EQ")
        {
            ++parser->cursor;
            const ScriptValue left = parse_script_typed_value(parser);
            const ScriptValue right = parse_script_typed_value(parser);
            grouped_value = left.index() != 0 && left == right;
        }
        else
        {
            continue;
        }
        grouped_value_ready = true;

apply_value:
        if(grouped_value_ready)
        {
            if(combine_with_and)
            {
                result = result != 0 && grouped_value != 0;
                combine_with_and = false;
            }
            else
            {
                result = grouped_value;
            }
        }
    }

    return SCRIPT_INTEGER_INVALID;
}


bool evaluate_runtime_condition_by_identity(void *identity)
{
    if(script_runtime_root == nullptr)
        return false;
    RuntimeTreeLink7C *link = script_runtime_root->global_link_007c_head;
    while(link != nullptr && link->identity != identity)
        link = link->next;
    if(link == nullptr)
        return false;
    const uint32_t result = evaluate_runtime_boolean_expression(&link->parser, true);

    return result != SCRIPT_INTEGER_INVALID && result != 0;
}


void append_natural_mouse_image_flag(std::string &buffer, uint32_t flags)
{
    while(flags != 0)
    {
        uint32_t emitted = 0;
        if((flags & SCRIPT_IMAGE_NATURAL_MOUSE) != 0)
        {
            emitted = 1;
            flags &= ~SCRIPT_IMAGE_NATURAL_MOUSE;
            append_script_text_scope(buffer, 0x0a000000);
            buffer += "NATURALMOUSE ";
        }
        if(emitted == 0)
            break;
    }
}


void serialize_image_flag_overrides(std::string &buffer, uint32_t flags)
{
    while(true)
    {
        bool emitted = false;
        if((flags & SCRIPT_IMAGE_PRIMARY) != 0)
        {
            emitted = true;
            flags &= ~SCRIPT_IMAGE_PRIMARY;
            append_script_text_scope(buffer, 0x0a000000);
            buffer += "PRIMARY ";
        }
        if((flags & SCRIPT_IMAGE_NO_PALETTE) != 0)
        {
            emitted = true;
            flags &= ~SCRIPT_IMAGE_NO_PALETTE;
            if((script_runtime_root->flags & SCRIPT_RUNTIME_NO_PALETTE_ADJUSTMENT) == 0)
            {
                append_script_text_scope(buffer, 0x0a000000);
                buffer += "NOPAL ";
            }
        }
        else if((script_runtime_root->flags & SCRIPT_RUNTIME_NO_PALETTE_ADJUSTMENT) != 0)
        {
            buffer += "/INVERT_NOPAL ";
        }
        if(!emitted || flags == 0)
            return;
    }
}


static ScriptValueType get_script_value_type(const ScriptValue &value)
{
    if(std::holds_alternative<ScriptBooleanValue>(value))
        return SCRIPT_VALUE_TYPE_BOOLEAN;
    if(std::holds_alternative<int32_t>(value))
        return SCRIPT_VALUE_TYPE_INTEGER;
    if(std::holds_alternative<std::string>(value))
        return SCRIPT_VALUE_TYPE_STRING;

    return SCRIPT_VALUE_TYPE_INVALID;
}


std::optional<ScriptValue> parse_script_parameter_token(std::string_view text, int32_t token_index, ScriptValueType expected_type)
{
    int32_t current_index = -1;
    size_t offset = 0;
    while(offset < text.size())
    {
        while(offset < text.size() && (text[offset] == '\t' || text[offset] == '\n' || text[offset] == '\r' || text[offset] == ' '))
            ++offset;
        if(offset >= text.size())
            break;
        ++current_index;
        if(current_index == token_index)
        {
            const size_t start = offset;
            while(offset < text.size() && text[offset] != '\t' && text[offset] != '\n' && text[offset] != '\r' && text[offset] != ' ')
                ++offset;
            ScriptParserState token_parser{};
            token_parser.text = text.substr(start, offset - start);
            ScriptValue value = parse_script_typed_value(&token_parser);
            const ScriptValueType actual_type = get_script_value_type(value);
            if(actual_type == SCRIPT_VALUE_TYPE_INVALID || (expected_type != SCRIPT_VALUE_TYPE_NONE && expected_type != actual_type))
                return std::nullopt;

            return value;
        }
        while(offset < text.size() && text[offset] != '\t' && text[offset] != '\n' && text[offset] != '\r' && text[offset] != ' ')
            ++offset;
    }

    return std::nullopt;
}


std::optional<ScriptValue> evaluate_script_parameter(ScriptParserState *parser, std::string_view name, ScriptValueType expected_type)
{
    if(parser->scratch_text == nullptr || parser->creation_text == nullptr)
        return std::nullopt;
    const int32_t token_index = find_whitespace_token_index(*parser->scratch_text, name);

    return parse_script_parameter_token(*parser->creation_text, token_index, expected_type);
}


int32_t parse_script_integer_expression(ScriptParserState *parser)
{
    if(parser == nullptr)
        return SCRIPT_INTEGER_INVALID;

    const uint32_t saved_cursor = parser->cursor;
    int32_t result = parse_script_integer_literal(parser);
    if(result != SCRIPT_INTEGER_INVALID)
        return result;

    std::optional<std::string> token = extract_script_token(parser);
    if(!token)
    {
        parser->cursor = saved_cursor;
        return SCRIPT_INTEGER_INVALID;
    }
    if(token->starts_with("PARAM"))
    {
        const std::optional<std::string> name = parse_script_value_token(parser);
        const std::optional<ScriptValue> parameter_value = name ? evaluate_script_parameter(parser, *name, SCRIPT_VALUE_TYPE_INTEGER) : std::nullopt;
        if(!parameter_value)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        return std::get<int32_t>(*parameter_value);
    }
    if(token->starts_with("RAND"))
    {
        int32_t minimum = parse_script_integer_expression(parser);
        if(minimum == SCRIPT_INTEGER_INVALID)
            minimum = -10000;
        int32_t maximum = parse_script_integer_expression(parser);
        if(maximum == SCRIPT_INTEGER_INVALID)
            maximum = 10000;
        return select_bounded_random_value(minimum, maximum);
    }
    if(token->starts_with("RELZ"))
    {
        const std::optional<std::string> name = parse_script_value_token(parser);
        if(!name)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        int32_t offset = parse_script_integer_expression(parser);
        if(offset == SCRIPT_INTEGER_INVALID)
            offset = 0;
        RuntimeTreeLink84 *link = find_global_runtime_tree_link_0084_by_name(*name);
        if(link == nullptr)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        return offset + (token->size() > 4 && (*token)[4] == 'X' ? link->x : link->y);
    }
    if(token->starts_with("RELI"))
    {
        const std::optional<std::string> name = parse_script_value_token(parser);
        if(!name)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        int32_t offset = parse_script_integer_expression(parser);
        if(offset == SCRIPT_INTEGER_INVALID)
            offset = 0;
        RuntimeTreePrimaryResourceLink *link = find_global_runtime_tree_primary_resource_link_by_name(*name);
        if(link == nullptr)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        return offset + (token->size() > 4 && (*token)[4] == 'X' ? link->x : link->y);
    }
    if(token->starts_with("RELM"))
    {
        int32_t offset = parse_script_integer_expression(parser);
        if(offset == SCRIPT_INTEGER_INVALID)
            offset = 0;
        int32_t runtime_value;
        script_runtime_root->get_property(token->size() > 4 && (*token)[4] == 'X' ? ScriptRuntimeProperty::POINTER_X : ScriptRuntimeProperty::POINTER_Y, nullptr, &runtime_value);
        return runtime_value + offset;
    }
    if(token->starts_with("VALUE"))
    {
        const std::optional<std::string> object_name = parse_script_value_token(parser);
        const std::optional<std::string> field_name = parse_script_value_token(parser);
        if(!object_name || !field_name)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        result = get_script_object_integer(*object_name, *field_name);
        if(result == SCRIPT_INTEGER_INVALID)
            parser->cursor = saved_cursor;
        return result;
    }
    if(token->starts_with("PHASE"))
    {
        token = parse_script_value_token(parser);
        if(!token)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        RuntimeTreePrimaryResourceLink *link = find_global_runtime_tree_primary_resource_link_by_name(*token);
        if(link == nullptr)
        {
            parser->cursor = saved_cursor;
            return SCRIPT_INTEGER_INVALID;
        }
        script_runtime_root->get_property(ScriptRuntimeProperty::RESOURCE_FRAME, &link->resource_identity, &result);
        return result;
    }

    parser->cursor = saved_cursor;

    return SCRIPT_INTEGER_INVALID;
}


std::optional<std::string> parse_script_value_token(ScriptParserState *parser)
{
    std::optional<std::string> value = extract_script_token(parser);
    if(!value)
        return std::nullopt;

    if(value->starts_with("PARAM"))
    {
        const std::optional<std::string> parameter_name = parse_script_value_token(parser);
        if(!parameter_name)
            return std::nullopt;
        const std::optional<ScriptValue> parameter = evaluate_script_parameter(parser, *parameter_name, SCRIPT_VALUE_TYPE_STRING);
        if(!parameter)
            return std::nullopt;
        value = std::get<std::string>(*parameter);
    }
    if(value->starts_with("SVALUE"))
    {
        const std::optional<std::string> object_name = parse_script_value_token(parser);
        const std::optional<std::string> field_name = parse_script_value_token(parser);
        if(!object_name || !field_name)
            return std::nullopt;
        value = get_script_object_string(*object_name, *field_name);
    }

    return value;
}


uint32_t parse_image_flag(ScriptParserState *parser)
{
    if(parser == nullptr)
        return SCRIPT_PARSE_END;

    const std::optional<std::string> token = extract_script_token(parser);
    if(!token)
        return SCRIPT_PARSE_END;
    if(token->starts_with("BVALUE"))
    {
        const std::optional<std::string> object_name = parse_script_value_token(parser);
        const std::optional<std::string> field_name = parse_script_value_token(parser);
        if(!object_name || !field_name)
            return SCRIPT_PARSE_END;
        ScriptValue value = SCRIPT_BOOLEAN_TRUE;
        return query_or_create_script_object_field(*object_name, *field_name, value);
    }
    if(token->starts_with("PARAM"))
    {
        const std::optional<std::string> parameter_name = parse_script_value_token(parser);
        const std::optional<ScriptValue> parameter_value = parameter_name ? evaluate_script_parameter(parser, *parameter_name, SCRIPT_VALUE_TYPE_BOOLEAN) : std::nullopt;
        if(!parameter_value)
            return SCRIPT_PARSE_END;
        return std::get<ScriptBooleanValue>(*parameter_value);
    }

    struct ImageFlagMapping
    {
        std::string_view name;
        uint32_t value;
    };
    static constexpr ImageFlagMapping mappings[]{
        { "PRIMARY",        0x00000001                },
        { "CONTROL",        0x00000020                },
        { "PERMANENT",      0x00000400                },
        { "LOAD_ONLY",      0x00000200                },
        { "DOUBLE",         0x00200000                },
        { "SEPARATED",      0x00000040                },
        { "STOPPED",        0x00000010                },
        { "NOSKIP",         0x00100000                },
        { "NOCLS",          0x01000000                },
        { "NOPAL",          0x04000000                },
        { "ON",             SCRIPT_BOOLEAN_TRUE       },
        { "OFF",            SCRIPT_BOOLEAN_FALSE      },
        { "NATURALMOUSE",   0x00010000                },
        { "DUAL",           0x00200000                },
        { "ONE_STEP",       0x00000200                },
        { "RESTART",        0x00020000                },
        { "NOFADE",         0x00000001                },
        { "PALFADE",        0x00000002                },
        { "FRAMEFADE",      0x00000004                },
        { "COLORED",        0x00000001                },
        { "LOWCASE",        0x00000010                },
        { "UPPCASE",        0x00000020                },
        { "NOINV",          RUNTIME_TREE_NO_INVENTORY },
        { "NOSAVE",         0x00000100                },
        { "RESIDENT",       0x00000400                },
        { "COMMENT",        0x00000800                },
        { "INVENTORY_PACK", 0x00001000                },
        { "NOMOUSE",        0x00002000                },
        { "NOCONTROL",      0x00004000                },
        { "AUTOCONTROL",    RUNTIME_TREE_AUTO_CONTROL },
        { "NONTRANSP",      0x00000020                },
        { "STATIC",         0x00000002                },
        { "FIXSIZE",        0x02000000                },
        { "FIXPOS",         0x04000000                },
        { "NOCOMMENT",      0x00000001                },
        { "PAL_NOADJUST",   0x04000000                },
    };
    for(const ImageFlagMapping &mapping : mappings)
        if(*token == mapping.name)
            return mapping.value;

    return 0;
}


bool parse_runtime_tree_command_target(ScriptParserState *parser, std::string &resource_name, std::string &tree_name, uint32_t *flags)
{
    uint32_t saved_cursor = parser->cursor;
    *flags = parse_image_flag(parser);
    if(*flags != 0)
    {
        if(*flags == SCRIPT_PARSE_END)
            *flags = 0;
        return false;
    }

    parser->cursor = saved_cursor;
    resource_name = parse_script_value_token(parser).value_or(std::string());
    saved_cursor = parser->cursor;
    *flags = parse_image_flag(parser);
    if(*flags == SCRIPT_PARSE_END)
    {
        tree_name = resource_name;
        resource_name = parser->resource->name;
        *flags = 0;
        return true;
    }
    if(*flags == 0)
    {
        parser->cursor = saved_cursor;
        tree_name = parse_script_value_token(parser).value_or(std::string());
        const uint32_t trailing_flags = parse_image_flag(parser);
        if((int32_t)trailing_flags > 0)
        {
            *flags = trailing_flags;
            return true;
        }
    }
    else
    {
        tree_name = resource_name;
        resource_name = parser->resource->name;
    }

    return true;
}


uint32_t apply_runtime_tree_image_flags(ScriptParserState *parser)
{
    auto *owner = (RuntimeTreeNode *)parser->owner;
    while(true)
    {
        const uint32_t flag = parse_image_flag(parser);
        if(flag == SCRIPT_PARSE_END)
            break;
        if(flag == 1)
            script_runtime_root->flags |= flag;
        else if(flag == 0x04000000)
            script_runtime_root->palette_flags |= flag;
        else
            owner->flags |= flag;
    }

    return 1;
}


RuntimeTreeNode *update_conditional_runtime_tree(ScriptParserState *parser)
{
    RuntimeTreeNode *owner = parser->owner;
    const std::optional<std::string> resource_name_value = parse_script_value_token(parser);
    if(!resource_name_value)
        return nullptr;
    std::string resource_name = *resource_name_value;
    std::optional<std::string> tree_name_value = parse_script_value_token(parser);
    std::string tree_name = tree_name_value.value_or(resource_name);
    RuntimeGenericResourceNode *resource = nullptr;
    if(!tree_name_value)
        resource = parser->resource;

    auto *node = static_cast<RuntimeTreeNode *>(find_runtime_tree_descendant_identity_by_name(owner, tree_name));
    bool saw_condition = false;
    uint8_t conditions_match = 1;
    void *parent_selector = owner;
    while(true)
    {
        uint32_t scope = parse_script_scope_code(parser);
        if(scope == SCRIPT_SCOPE_VALUE)
        {
            saw_condition = true;
            const std::optional<std::string> object_name = parse_script_value_token(parser);
            const std::optional<std::string> field_name = parse_script_value_token(parser);
            if(object_name && field_name)
            {
                const ScriptValue value = parse_script_typed_value(parser);
                if(!std::holds_alternative<std::monostate>(value))
                    conditions_match = (uint8_t)(conditions_match != 0 && compare_script_object_field(*object_name, *field_name, value));
            }
        }
        else if(scope == SCRIPT_SCOPE_GLOBAL)
        {
            if(owner->parent == (RuntimeTreeNode *)(intptr_t)-1)
                return nullptr;
            parent_selector = (void *)(intptr_t)-1;
        }
        else if(scope == SCRIPT_SCOPE_CONTAINER_CONDITION)
        {
            saw_condition = true;
            const std::optional<std::string> container_name = parse_script_value_token(parser);
            if(container_name)
                conditions_match = (uint8_t)(conditions_match != 0 && script_object_container_state_matches_by_name(container_name->c_str()));
        }

        if(scope == SCRIPT_PARSE_END)
        {
            if(node != nullptr && (node->flags & RUNTIME_TREE_COMMENT) != 0)
            {
                destroy_runtime_tree_node(node, nullptr);
                return nullptr;
            }
            if(saw_condition)
            {
                if(node == nullptr)
                {
                    if(conditions_match != 0)
                    {
                        if(tree_name_value)
                            resource = find_or_load_runtime_generic_resource(resource_name);
                        node = create_runtime_tree_node(resource, parent_selector, tree_name, {});
                        if(node != nullptr && parent_selector != (void *)(intptr_t)-1)
                            node->flags |= RUNTIME_TREE_AUTO_CONTROL;
                    }
                }
                else if(conditions_match == 0 && (node->flags & RUNTIME_TREE_AUTO_CONTROL) != 0)
                {
                    destroy_runtime_tree_node(node, nullptr);
                    node = nullptr;
                }
            }
            return node;
        }
    }
}


RuntimeTreeNode *create_conditional_runtime_tree(ScriptParserState *parser)
{
    RuntimeTreeNode *owner = parser->owner;
    const std::optional<std::string> resource_name_value = parse_script_value_token(parser);
    if(!resource_name_value)
        return nullptr;
    std::string resource_name = *resource_name_value;
    std::optional<std::string> tree_name_value = parse_script_value_token(parser);
    std::string tree_name = tree_name_value.value_or(resource_name);
    RuntimeGenericResourceNode *resource = nullptr;
    if(!tree_name_value)
        resource = parser->resource;

    bool saw_condition = false;
    void *parent_selector = owner;
    while(true)
    {
        uint32_t scope = parse_script_scope_code(parser);
        if(scope == SCRIPT_SCOPE_VALUE)
        {
            saw_condition = true;
            const std::optional<std::string> object_name = parse_script_value_token(parser);
            const std::optional<std::string> field_name = parse_script_value_token(parser);
            if(object_name && field_name)
            {
                const ScriptValue value = parse_script_typed_value(parser);
                if(!std::holds_alternative<std::monostate>(value) && !compare_script_object_field(*object_name, *field_name, value))
                    return nullptr;
            }
        }
        else if(scope == SCRIPT_SCOPE_GLOBAL)
        {
            if(owner->parent == (RuntimeTreeNode *)(intptr_t)-1)
                return nullptr;
            parent_selector = (void *)(intptr_t)-1;
        }
        else if(scope == SCRIPT_SCOPE_CONTAINER_CONDITION)
        {
            saw_condition = true;
            const std::optional<std::string> container_name = parse_script_value_token(parser);
            if(container_name && !script_object_container_state_matches_by_name(container_name->c_str()))
                return nullptr;
        }

        if(scope == SCRIPT_PARSE_END)
        {
            if(tree_name_value)
                resource = find_or_load_runtime_generic_resource(resource_name);
            RuntimeTreeNode *node = create_runtime_tree_node(resource, parent_selector, tree_name, {});
            if(saw_condition && node != nullptr && parent_selector != (void *)(intptr_t)-1)
                node->flags |= RUNTIME_TREE_AUTO_CONTROL;
            return node;
        }
    }
}


int32_t parse_script_integer_literal(ScriptParserState *parser)
{
    uint32_t offset = parser->cursor;
    bool negative = false;
    while(true)
    {
        if(offset >= parser->text.size())
            return SCRIPT_INTEGER_INVALID;
        switch(parser->text[offset])
        {
        case '(':
        {
            if(parser->text.size() - 1 <= offset)
                return SCRIPT_INTEGER_INVALID;
            char character;
            do
            {
                character = parser->text[offset + 1];
                ++offset;
                if(offset >= parser->text.size())
                    break;
                if(character == ')')
                    break;
            } while(character != '[');
            if(character != ')')
                return SCRIPT_INTEGER_INVALID;
        }
            [[fallthrough]];
        case '\t':
        case '\n':
        case '\r':
        case ' ':
        case ',':
        case ':':
            ++offset;
            continue;
        case '-':
            negative = true;
            [[fallthrough]];
        case '+':
            ++offset;
            break;

        case '/':
        case ';':
        case '[':
            return SCRIPT_INTEGER_INVALID;
        default:
            break;
        }
        break;
    }

    int32_t value = 0;
    bool no_digits = true;
    while(offset < parser->text.size())
    {
        const char character = parser->text[offset];
        if(character < '0' || character > '9')
            break;
        value = character - '0' + value * 10;
        ++offset;
        no_digits = false;
    }
    if(no_digits)
        return SCRIPT_INTEGER_INVALID;
    parser->cursor = offset;

    return negative ? -value : value;
}


uint32_t parse_script_property_code(ScriptParserState *parser)
{
    if(parser == nullptr)
        return SCRIPT_PARSE_END;
    const std::optional<std::string> name = extract_script_property_name(parser);
    if(!name)
        return SCRIPT_PARSE_END;

    struct Mapping
    {
        std::string_view name;
        uint32_t code;
    };
    static constexpr Mapping mappings[]{
        { "object",      0x01 },
        { "image",       0x05 },
        { "zone",        0x02 },
        { "mouse",       0x04 },
        { "event",       0x03 },
        { "local",       0x06 },
        { "command",     0x07 },
        { "list",        0x08 },
        { "path",        0x09 },
        { "load",        0x0c },
        { "sublocation", 0x0a },
        { "section",     0x0e },
        { "source",      0x0d },
        { "font",        0x10 },
        { "fademask",    0x0b },
        { "time",        0x0f },
        { "text",        0x30 },
        { "language",    0x20 },
        { "inventory",   0x40 },
        { "flags",       0x50 },
        { "try",         0x60 },
        { "catch",       0x70 },
        { "volume",      0x80 },
        { "exception",   0x90 },
        { "drivespeed",  0xa0 },
        { "exfiles",     0xb0 },
        { "class",       0xc0 },
        { "template",    0xd0 },
        { "params",      0xe0 },
        { "layer",       0xf0 },
    };
    for(const Mapping &mapping : mappings)
        if(*name == mapping.name)
            return mapping.code;

    return 0;
}


uint32_t parse_script_scope_code(ScriptParserState *parser)
{
    if(parser == nullptr)
        return SCRIPT_PARSE_END;
    const std::optional<std::string> name = extract_script_scope_name(parser);
    if(!name)
        return SCRIPT_PARSE_END;

    struct Mapping
    {
        std::string_view name;
        uint32_t code;
    };
    static constexpr Mapping mappings[]{
        { "FILE",         SCRIPT_SCOPE_FILE                },
        { "LIST",         SCRIPT_SCOPE_LIST                },
        { "GLOBAL",       SCRIPT_SCOPE_GLOBAL              },
        { "RECT",         SCRIPT_SCOPE_RECTANGLE           },
        { "F",            SCRIPT_SCOPE_FLAGS               },
        { "POS",          SCRIPT_SCOPE_POSITION            },
        { "MOUSE",        SCRIPT_SCOPE_MOUSE               },
        { "AMOUSE",       SCRIPT_SCOPE_ALTERNATE_MOUSE     },
        { "DEST",         SCRIPT_SCOPE_DESTINATION         },
        { "SOUR",         SCRIPT_SCOPE_SOURCE              },
        { "ZONE",         SCRIPT_SCOPE_ZONE                },
        { "COMM",         SCRIPT_SCOPE_COMMAND             },
        { "PCOMM",        SCRIPT_SCOPE_PARENT_COMMAND      },
        { "OWNER",        SCRIPT_SCOPE_OWNER               },
        { "C",            SCRIPT_SCOPE_CONTAINER_CONDITION },
        { "RATIO",        SCRIPT_SCOPE_RATIO               },
        { "RAD",          SCRIPT_SCOPE_RADIUS              },
        { "LINE",         SCRIPT_SCOPE_LINE                },
        { "TIME",         SCRIPT_SCOPE_TIME                },
        { "PATH",         SCRIPT_SCOPE_PATH                },
        { "IMAGE",        SCRIPT_SCOPE_IMAGE               },
        { "LOOP",         SCRIPT_SCOPE_LOOP                },
        { "R",            SCRIPT_SCOPE_RANDOM              },
        { "P",            SCRIPT_SCOPE_PRIORITY            },
        { "KEYUP",        SCRIPT_SCOPE_KEY_UP              },
        { "TRANSPARENT",  SCRIPT_SCOPE_TRANSPARENT         },
        { "TEXT",         SCRIPT_SCOPE_TEXT                },
        { "FONT",         SCRIPT_SCOPE_FONT                },
        { "V",            SCRIPT_SCOPE_VALUE               },
        { "UPDOWN",       SCRIPT_SCOPE_UP_DOWN             },
        { "NOMATCHES",    SCRIPT_SCOPE_NO_MATCHES          },
        { "Z",            SCRIPT_SCOPE_Z                   },
        { "LAYER",        SCRIPT_SCOPE_LAYER               },
        { "INVERT_NOPAL", SCRIPT_SCOPE_INVERT_NO_PALETTE   },
    };
    for(const Mapping &mapping : mappings)
        if(*name == mapping.name)
            return mapping.code;

    return 0;
}


uint32_t parse_script_opcode(ScriptParserState *parser)
{
    if(parser == nullptr)
        return SCRIPT_PARSE_END;
    const std::optional<std::string> name = extract_script_scope_name(parser);
    if(!name)
        return SCRIPT_PARSE_END;

    struct Mapping
    {
        std::string_view name;
        uint32_t code;
    };
    static constexpr Mapping mappings[]{
        { "PLOAD",           0x40000000 },
        { "PRELOAD",         0x50000000 },
        { "GPLOAD",          0x00007000 },
        { "CHLOAD",          0x00008000 },
        { "LOADNOFADE",      0x40000001 },
        { "RELOADNOFADE",    0x50000001 },
        { "PEXIT",           0x70000000 },
        { "CONTINUE",        0xb0000000 },
        { "SPLOAD",          0x60000000 },
        { "SET",             0x80000000 },
        { "PLAY",            0x90000000 },
        { "WAIT",            0xa0000000 },
        { "LSCROLL",         0xc0000000 },
        { "RSCROLL",         0xd0000000 },
        { "MOVZ",            0xe0000000 },
        { "WAITB",           0xf0000000 },
        { "LCYCLE",          0x00010000 },
        { "INCLUDE",         0x00020000 },
        { "EXCLUDE",         0x00030000 },
        { "SWRAND",          0x00040000 },
        { "SWLOCK",          0x00050000 },
        { "BREAK",           0x00060000 },
        { "RAND",            0x00070000 },
        { "COND",            0x00080000 },
        { "MOVI",            0x00090000 },
        { "LABEL",           0x000a0000 },
        { "GOTO",            0x000b0000 },
        { "STOP",            0x000c0000 },
        { "QUIT",            0x000d0000 },
        { "FCHANGE",         0x000e0000 },
        { "SLEEP",           0x000f0000 },
        { "DISABLE",         0x00001000 },
        { "ENABLE",          0x00000001 },
        { "ADD",             0x00003000 },
        { "SWVALUE",         0x00004000 },
        { "VALUE",           0x00005000 },
        { "CSEND",           0x00006000 },
        { "COPY",            0x00009000 },
        { "DRAW_BEGIN",      0x0000a000 },
        { "DRAW_END",        0x0000b000 },
        { "GAME",            0x0000c000 },
        { "GEXIT",           0x0000d000 },
        { "HIDE_MOUSE",      0x0000e000 },
        { "SHOW_MOUSE",      0x0000f000 },
        { "COMMENT",         0x00000100 },
        { "INPSTR",          0x00000200 },
        { "MESSAGE",         0x00000300 },
        { "CLS",             0x00000400 },
        { "EMPTY",           0x00000500 },
        { "FADE",            0x00000600 },
        { "CATCH",           0x00000700 },
        { "DISABLE_GLOBALS", 0x00000800 },
        { "SUB",             0x00000900 },
        { "MUL",             0x00000a00 },
        { "DIV",             0x00000b00 },
        { "IF",              0x00000c00 },
    };
    for(const Mapping &mapping : mappings)
        if(*name == mapping.name)
            return mapping.code;

    return 0;
}


std::string_view file_name_from_logical_path(std::string_view path)
{
    const size_t separator = path.find_last_of("/\\");

    return separator == std::string_view::npos ? path : path.substr(separator + 1);
}


std::string_view runtime_tree_command_name(uint32_t command)
{
    if(command == 0x40000000)
        return "PLOAD";
    if(command == 0x40000001)
        return "LOADNOFADE";
    if(command == 0x50000000)
        return "PRELOAD";
    if(command == 0x50000001)
        return "RELOADNOFADE";

    return {};
}


ScriptObjectState *create_script_object_state(std::string_view name)
{
    auto *object = add_owned_object(script_runtime_root->ownership.script_objects);
    object->name = name;
    object->identity = object;

    return object;
}


uint32_t parse_script_object_state(ScriptParserState *parser)
{
    std::optional<std::string> parsed_name = parse_script_value_token(parser);
    if(!parsed_name)
        return 0;
    std::string name = std::move(*parsed_name);
    ScriptObjectState *previous = nullptr;
    ScriptObjectState *object = script_runtime_root->objects;
    while(object != nullptr && object->name != name)
    {
        previous = object;
        object = object->next;
    }
    if(object == nullptr)
    {
        object = create_script_object_state(name);
        if(previous == nullptr)
            script_runtime_root->objects = object;
        else
            previous->next = object;
    }
    object->image_flags |= script_runtime_root->palette_flags;

    bool invert_no_palette = false;
    while(true)
    {
        parsed_name = parse_script_value_token(parser);
        uint32_t code = SCRIPT_PARSE_END;
        if(parsed_name)
        {
            name = std::move(*parsed_name);
            if(object->field_count < 0x20)
            {
                std::string string_value;
                uint32_t value = (uint32_t)parse_script_integer_expression(parser);
                if(value == SCRIPT_INTEGER_INVALID)
                {
                    const uint32_t cursor = parser->cursor;
                    value = parse_image_flag(parser);
                    if(value == 0)
                    {
                        parser->cursor = cursor;
                        const std::optional<std::string> parsed_string = parse_script_value_token(parser);
                        if(!parsed_string)
                            continue;
                        string_value = *parsed_string;
                        value = SCRIPT_INTEGER_INVALID;
                    }
                }
                uint32_t index = 0;
                while(index < object->field_count && object->field_names[index] != name)
                    ++index;
                const uint32_t bit = 1u << (index & 0x1f);
                if(value == SCRIPT_BOOLEAN_TRUE)
                {
                    object->active_field_mask |= bit;
                }
                else if(value == SCRIPT_BOOLEAN_FALSE)
                {
                    object->active_field_mask &= ~bit;
                }
                else if(value == SCRIPT_INTEGER_INVALID)
                {
                    object->string_values[index] = string_value;
                    object->active_field_mask |= bit;
                }
                else
                {
                    object->integer_values[index] = (int32_t)value;
                    if((int32_t)value < 1)
                        object->active_field_mask &= ~bit;
                    else
                        object->active_field_mask |= bit;
                }
                if(index == object->field_count)
                {
                    object->field_names[index] = name;
                    ++object->field_count;
                }
            }
            continue;
        }

        code = parse_script_scope_code(parser);
        if(code == 0x00060000)
        {
            invert_no_palette = true;
        }
        else if(code == 0x0a000000)
        {
            code = parse_image_flag(parser);
            if(code == 0x10000)
                object->mouse_flags |= SCRIPT_IMAGE_NATURAL_MOUSE;
            else
                object->image_flags |= code;
        }
        else if(code == 0x0c000000)
        {
            if(parsed_name = parse_script_value_token(parser))
            {
                name = std::move(*parsed_name);
                for(uint32_t index = 0; index < script_runtime_root->command_definition_count; ++index)
                {
                    if(script_runtime_root->command_definitions[index].name == name)
                    {
                        object->command_mask |= 1u << (index & 0x1f);
                        break;
                    }
                }
            }
        }
        else if(code == 0x0d000000)
        {
            if(parsed_name = parse_script_value_token(parser))
                object->mouse_visual_name = *parsed_name;
        }
        else if(code == 0x20000000)
        {
            if(parsed_name = parse_script_value_token(parser))
                object->alternate_mouse_visual_name = *parsed_name;
        }
        if(code == SCRIPT_PARSE_END)
        {
            if((object->mouse_flags & SCRIPT_IMAGE_NATURAL_MOUSE) == 0)
            {
                if(invert_no_palette)
                    object->image_flags ^= SCRIPT_IMAGE_NO_PALETTE;
            }
            else
            {
                object->visual_object = find_runtime_visual_object(object->mouse_visual_name);
                object->alternate_visual_object = find_runtime_visual_object(object->alternate_mouse_visual_name);
            }
            return object->field_count;
        }
    }
}


ScriptObjectState *find_script_object_by_identity(void *identity)
{
    for(ScriptObjectState *object = script_runtime_root->objects; object != nullptr; object = object->next)
        if(object->identity == identity)
            return object;
    for(ScriptObjectContainer *container = script_runtime_root->containers; container != nullptr; container = container->next)
    {
        for(uint32_t index = 0; index < container->slot_count; ++index)
        {
            ScriptObjectState *object = container->slots[index].object;
            if(object != nullptr && object->identity == identity)
                return object;
        }
    }

    return nullptr;
}


int32_t query_or_create_script_object_field(std::string_view object_name, std::string_view field_name, ScriptValue &value)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object == nullptr)
        return SCRIPT_INTEGER_INVALID;
    for(uint32_t index = 0; index < object->field_count; ++index)
    {
        if(object->field_names[index] == field_name)
        {
            uint32_t bit = 1u << index;
            return (object->active_field_mask & bit) != 0 ? SCRIPT_BOOLEAN_TRUE : SCRIPT_BOOLEAN_FALSE;
        }
    }
    uint32_t index = object->field_count;
    if(index >= 32)
        return SCRIPT_INTEGER_INVALID;
    uint32_t bit = 1u << index;
    if(const auto *boolean_value = std::get_if<ScriptBooleanValue>(&value))
    {
        if(*boolean_value == SCRIPT_BOOLEAN_TRUE)
            object->active_field_mask |= bit;
        else if(*boolean_value == SCRIPT_BOOLEAN_FALSE)
            object->active_field_mask &= ~bit;
    }
    else if(const auto *integer_value = std::get_if<int32_t>(&value))
    {
        object->integer_values[index] = *integer_value;
        if(*integer_value < 1)
            object->active_field_mask &= ~bit;
        else
            object->active_field_mask |= bit;
    }
    else if(const auto *string_value = std::get_if<std::string>(&value))
    {
        object->string_values[index] = *string_value;
        if(string_value->empty())
            object->active_field_mask &= ~bit;
        else
            object->active_field_mask |= bit;
    }
    else
    {
        return SCRIPT_INTEGER_INVALID;
    }
    object->field_names[index] = field_name;
    ++object->field_count;

    return (object->active_field_mask & bit) != 0 ? SCRIPT_BOOLEAN_TRUE : SCRIPT_BOOLEAN_FALSE;
}


int32_t get_script_object_integer(std::string_view object_name, std::string_view field_name)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object != nullptr)
    {
        for(uint32_t index = 0; index < object->field_count; ++index)
            if(object->field_names[index] == field_name)
                return object->integer_values[index];
    }

    return SCRIPT_INTEGER_INVALID;
}


std::optional<std::string> get_script_object_string(std::string_view object_name, std::string_view field_name)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object != nullptr)
    {
        for(uint32_t index = 0; index < object->field_count; ++index)
            if(object->field_names[index] == field_name)
                return object->string_values[index];
    }

    return std::nullopt;
}


int32_t add_script_object_integer(std::string_view object_name, std::string_view field_name, int32_t delta)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object != nullptr)
    {
        for(uint32_t index = 0; index < object->field_count; ++index)
        {
            if(object->field_names[index] == field_name)
            {
                int32_t value = object->integer_values[index] + delta;
                uint32_t bit = 1u << index;
                if(value < 1)
                    object->active_field_mask &= ~bit;
                else
                    object->active_field_mask |= bit;
                object->integer_values[index] = value;
                return value;
            }
        }
    }

    return SCRIPT_INTEGER_INVALID;
}


bool compare_script_object_field(std::string_view object_name, std::string_view field_name, const ScriptValue &value)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object != nullptr)
    {
        for(uint32_t index = 0; index < object->field_count; ++index)
        {
            if(object->field_names[index] == field_name)
            {
                if(const auto *boolean_value = std::get_if<ScriptBooleanValue>(&value))
                {
                    const ScriptBooleanValue field_value = (object->active_field_mask & (1u << index)) != 0 ? SCRIPT_BOOLEAN_TRUE : SCRIPT_BOOLEAN_FALSE;
                    return *boolean_value == field_value;
                }
                if(const auto *integer_value = std::get_if<int32_t>(&value))
                    return object->integer_values[index] == *integer_value;
                if(const auto *string_value = std::get_if<std::string>(&value))
                    return object->string_values[index] == *string_value;
            }
        }
    }

    return true;
}


bool has_script_object_field(std::string_view object_name, std::string_view field_name)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object != nullptr)
    {
        for(uint32_t index = 0; index < object->field_count; ++index)
            if(object->field_names[index] == field_name)
                return true;
    }

    return false;
}


RuntimeFixedNameListNode *find_runtime_fixed_name_list_node(std::string_view name)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    for(RuntimeFixedNameListNode *node = script_runtime_root->fixed_name_nodes; node != nullptr; node = node->next)
        if(name == node->name)
            return node;

    return nullptr;
}


uint32_t parse_script_file_value(ScriptParserState *parser, std::string &value, std::string *serialized_value)
{
    const std::optional<std::string> parsed_value = parse_script_value_token(parser);
    if(!parsed_value)
        return SCRIPT_PARSE_END;
    value = *parsed_value;

    if(!script_runtime_root->language.empty() && value.find('.') == std::string::npos)
        value += script_runtime_root->language;

    if(serialized_value != nullptr)
    {
        *serialized_value += value;
        const uint32_t saved_cursor = parser->cursor;
        const std::optional<std::string> next_value = parse_script_value_token(parser);
        if(next_value)
        {
            *serialized_value += ':';
            *serialized_value += *next_value;
        }
        parser->cursor = saved_cursor;
        *serialized_value += ' ';
    }

    const uint32_t result = (uint32_t)parse_script_integer_expression(parser);
    const uint32_t required_value = script_runtime_root->resource_variant;
    if(result != SCRIPT_INTEGER_INVALID && result != required_value)
    {
        value.clear();
        return SCRIPT_PARSE_END;
    }

    return result;
}


uint32_t create_or_update_runtime_fixed_name_node(ScriptParserState *parser)
{
    const std::optional<std::string> name = parse_script_value_token(parser);
    if(!name)
        return 0;

    RuntimeFixedNameListNode *previous = nullptr;
    RuntimeFixedNameListNode *node = script_runtime_root->fixed_name_nodes;
    while(node != nullptr && node->name != *name)
    {
        previous = node;
        node = node->next;
    }

    const bool created = node == nullptr;
    if(created)
    {
        node = add_owned_object(script_runtime_root->ownership.fixed_name_nodes);
        node->identity = node;
        node->resource_flags = SCRIPT_IMAGE_NO_PALETTE;
        node->name = *name;
    }

    for(;;)
    {
        uint32_t code = parse_script_scope_code(parser);
        if(code == 0x01000000)
        {
            node->previous_resource_identity = node->resource_identity;
            node->resource_identity = nullptr;
            parse_script_file_value(parser, node->serialized_value, nullptr);
        }
        else if(code == 0x0a000000)
        {
            code = parse_image_flag(parser);
            if(code == 1)
            {
                node->resource_flags &= ~SCRIPT_IMAGE_NO_PALETTE;
            }
            else if(code == 0x04000000)
            {
                node->resource_flags |= SCRIPT_IMAGE_NO_PALETTE;
                continue;
            }
            node->flags |= code;
        }

        if(code == SCRIPT_PARSE_END)
        {
            if(created)
            {
                if(previous == nullptr)
                    script_runtime_root->fixed_name_nodes = node;
                else
                    previous->next = node;
            }
            return 1;
        }
    }
}


void destroy_runtime_fixed_name_list_nodes()
{
    if(script_runtime_root != nullptr)
    {
        RuntimeFixedNameListNode *node = script_runtime_root->fixed_name_nodes;
        while(node != nullptr)
        {
            RuntimeFixedNameListNode *next = node->next;
            remove_owned_object(script_runtime_root->ownership.fixed_name_nodes, node);
            node = next;
        }
        script_runtime_root->fixed_name_nodes = nullptr;
    }
}


void destroy_script_object_states()
{
    if(script_runtime_root != nullptr)
    {
        ScriptObjectState *object = script_runtime_root->objects;
        while(object != nullptr)
        {
            ScriptObjectState *next = object->next;
            remove_owned_object(script_runtime_root->ownership.script_objects, object);
            object = next;
        }
        script_runtime_root->objects = nullptr;
    }
}


bool remove_runtime_visual_object(void *identity)
{
    RuntimeVisualObject *previous = nullptr;
    RuntimeVisualObject *object = script_runtime_root->visual_objects;
    while(object != nullptr && object->identity != identity)
    {
        previous = object;
        object = object->next;
    }
    if(object == nullptr)
        return false;
    if(previous == nullptr)
        script_runtime_root->visual_objects = object->next;
    else
        previous->next = object->next;

    return remove_owned_object(script_runtime_root->ownership.visual_objects, object);
}


void destroy_runtime_visual_objects()
{
    RuntimeVisualObject *object = script_runtime_root->visual_objects;
    while(object != nullptr)
    {
        RuntimeVisualObject *next = object->next;
        remove_owned_object(script_runtime_root->ownership.visual_objects, object);
        object = next;
    }
    script_runtime_root->visual_objects = nullptr;
}


ScriptObjectState *find_script_object_by_name(std::string_view name)
{
    for(ScriptObjectState *object = script_runtime_root->objects; object != nullptr; object = object->next)
        if(object->name == name)
            return object;
    for(ScriptObjectContainer *container = script_runtime_root->containers; container != nullptr; container = container->next)
    {
        for(uint32_t index = 0; index < container->slot_count; ++index)
        {
            ScriptObjectState *object = container->slots[index].object;
            if(object != nullptr && object->name == name)
                return object;
        }
    }

    return nullptr;
}


ScriptObjectState *resolve_state_field_reference(std::string_view object_name, std::string_view field_name, const ScriptValue &value)
{
    ScriptObjectState *object = find_script_object_by_name(object_name);
    if(object == nullptr)
        return nullptr;
    uint32_t index = 0;
    while(index < object->field_count && object->field_names[index] != field_name)
        ++index;
    if(index >= 32)
        return object;
    uint32_t bit = 1u << index;
    if(const auto *boolean_value = std::get_if<ScriptBooleanValue>(&value))
    {
        if(*boolean_value == SCRIPT_BOOLEAN_TRUE)
            object->active_field_mask |= bit;
        else if(*boolean_value == SCRIPT_BOOLEAN_FALSE)
            object->active_field_mask &= ~bit;
    }
    else if(const auto *integer_value = std::get_if<int32_t>(&value))
    {
        object->integer_values[index] = *integer_value;
        if(object->integer_values[index] < 1)
            object->active_field_mask &= ~bit;
        else
            object->active_field_mask |= bit;
    }
    else if(const auto *string_value = std::get_if<std::string>(&value))
    {
        object->string_values[index] = *string_value;
        if(string_value->empty())
            object->active_field_mask &= ~bit;
        else
            object->active_field_mask |= bit;
    }
    if(object->field_count == index)
    {
        object->field_names[index] = field_name;
        ++object->field_count;
    }

    return object;
}

}
