#include "runtime_tree.h"
#include <algorithm>
#include <utility>
#include "runtime_internal.h"



namespace freegag
{

void set_script_runtime_flags(uint32_t mask, int enabled)
{
    if(script_runtime_root != nullptr)
    {
        if(enabled != 0)
            script_runtime_root->flags |= mask;
        else
            script_runtime_root->flags &= ~mask;
    }
}


void reset_script_runtime_transient_indices()
{
    if(script_runtime_root != nullptr)
    {
        script_runtime_root->transient_index_1 = 0;
        script_runtime_root->transient_index_2 = 0;
    }
}


RuntimeGenericResourceNode *find_runtime_generic_resource(void *identity)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    for(RuntimeGenericResourceNode *node = script_runtime_root->generic_resources; node != nullptr; node = node->next)
        if(node->identity == identity)
            return node;

    return nullptr;
}


void remove_all_runtime_generic_resources()
{
    if(script_runtime_root == nullptr)
        return;
    RuntimeGenericResourceNode *node = script_runtime_root->generic_resources;
    while(node != nullptr)
    {
        RuntimeGenericResourceNode *next = node->next;
        remove_runtime_generic_resource(node->identity);
        node = next;
    }
}


uintptr_t dispatch_runtime_tree_section_command(ScriptParserState *parser)
{
    parser->owner->flags &= ~RUNTIME_TREE_SECTION_FALLBACK_ENABLED;
    auto resource_name = parse_script_value_token(parser);
    if(!resource_name)
        return 0;
    std::string creation_text = extract_script_parenthesized_text(parser).value_or(std::string());
    RuntimeGenericResourceNode *resource;
    auto section_name = parse_script_value_token(parser);
    if(!section_name)
    {
        resource = parser->resource;
        section_name = *resource_name;
    }
    else
    {
        resource = find_or_load_runtime_generic_resource(*resource_name);
        if(resource == nullptr)
            return 0;
        creation_text = extract_script_parenthesized_text(parser).value_or(std::string());
    }
    RuntimeTreeNode *result = dispatch_runtime_tree_section(resource, parser->owner, *section_name, creation_text);

    return result == parser->owner ? 0 : (uintptr_t)result;
}


RuntimeTreeNode *create_runtime_tree_command(ScriptParserState *parser)
{
    RuntimeTreeNode *owner = parser->owner;
    auto resource_name = parse_script_value_token(parser);
    if(!resource_name)
        return nullptr;
    auto tree_name = parse_script_value_token(parser);
    void *parent_selector = nullptr;
    while(true)
    {
        const uint32_t scope = parse_script_scope_code(parser);
        if(scope == SCRIPT_SCOPE_GLOBAL)
        {
            if(owner->parent == (RuntimeTreeNode *)(intptr_t)-1)
                return nullptr;
            parent_selector = (void *)(intptr_t)-1;
        }
        if(scope == SCRIPT_PARSE_END)
            break;
    }
    RuntimeGenericResourceNode *resource;
    if(!tree_name)
    {
        tree_name = *resource_name;
        resource = parser->resource;
    }
    else
    {
        resource = find_or_load_runtime_generic_resource(*resource_name);
    }

    return create_runtime_tree_node(resource, parent_selector, *tree_name, {});
}


void set_runtime_generic_resource_position(void *identity, uint32_t position)
{
    if(script_runtime_root == nullptr)
        return;
    for(RuntimeGenericResourceNode *node = script_runtime_root->generic_resources; node != nullptr; node = node->next)
    {
        if(node->identity == identity)
        {
            if(position < node->resource_metadata)
                node->current_position = position;
            return;
        }
    }
}


std::optional<std::string> read_runtime_generic_resource_token(void *identity, uint8_t delimiter)
{
    RuntimeGenericResourceNode *resource = find_runtime_generic_resource(identity);
    if(resource == nullptr)
        return std::nullopt;
    const auto *data = (const uint8_t *)resource->resource_data;
    uint32_t length = resource->resource_metadata;
    uint32_t position = resource->current_position;
    while(position < length)
    {
        uint8_t value = data[position];
        if(value == delimiter || value == ';' || (value != '\r' && value != '\n'))
            break;
        ++position;
    }
    const uint32_t token_start = position;
    while(position < length && data[position] != delimiter && data[position] != ';')
        ++position;
    std::string result((const char *)data + token_start, position - token_start);
    if(position < length && data[position] != ';')
        ++position;
    resource->current_position = position;

    return result;
}


RuntimeGenericResourceNode *find_or_load_runtime_generic_resource(std::string_view resource_name)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    const std::string name(file_name_from_logical_path(resource_name));
    RuntimeGenericResourceNode *last = nullptr;
    for(RuntimeGenericResourceNode *node = script_runtime_root->generic_resources; node != nullptr; node = node->next)
    {
        last = node;
        if(compare_ascii_case_insensitive(name, node->name) == 0)
            return (RuntimeGenericResourceNode *)node->identity;
    }
    void *resource_data = nullptr;
    uint32_t resource_metadata = 0;
    script_runtime_root->load_resource(name, &resource_data, &resource_metadata);
    if(resource_data == nullptr)
        return nullptr;
    auto *node = add_owned_object(script_runtime_root->ownership.generic_resources);
    node->name = name;
    node->identity = node;
    node->resource_data = resource_data;
    node->resource_metadata = resource_metadata;
    if(last != nullptr)
        last->next = node;
    else
        script_runtime_root->generic_resources = node;

    return node;
}


RuntimeTreeParserContext *find_or_create_runtime_tree_parser_context(RuntimeTreeNode *owner, std::string_view name, RuntimeGenericResourceNode *resource, uint32_t start_offset,
    std::string_view creation_text)
{
    RuntimeTreeParserContext *last = nullptr;
    for(RuntimeTreeParserContext *context = owner->parser_contexts; context != nullptr; context = context->next)
    {
        last = context;
        if(context->name == name)
            return context;
    }
    auto *context = add_owned_object(script_runtime_root->ownership.parser_contexts);
    context->name = name;
    context->creation_text = creation_text;
    context->parser = {
        owner,
        context->name,
        &context->creation_text,
        &context->scratch_text,
        resource,
        std::string_view((const char *)resource->resource_data, resource->resource_metadata),
        start_offset,
        start_offset,
        nullptr,
    };
    resource->current_position = start_offset;
    ++resource->active_references;
    if(last != nullptr)
        last->next = context;
    else
        owner->parser_contexts = context;

    return context;
}


void release_runtime_tree_parser_contexts(RuntimeTreeNode *owner)
{
    RuntimeTreeParserContext *context = owner->parser_contexts;
    while(context != nullptr)
    {
        RuntimeTreeParserContext *next = context->next;
        if(context->parser.resource->active_references != 0)
            --context->parser.resource->active_references;
        if(context->parser.resource->active_references == 0)
            remove_runtime_generic_resource(context->parser.resource);
        remove_owned_object(script_runtime_root->ownership.parser_contexts, context);
        context = next;
    }
}


RuntimeTreeParserContext *find_existing_runtime_tree_parser_context(RuntimeTreeNode *owner, std::string_view name)
{
    RuntimeTreeParserContext *context = owner->parser_contexts;
    while(context != nullptr && context->name != name)
        context = context->next;

    return context;
}


RuntimeTreeNode *dispatch_runtime_tree_parser(RuntimeTreeParserContext *context)
{
    ScriptParserState *parser = &context->parser;
    RuntimeTreeNode *owner = parser->owner;
    uint32_t property_cursor = parser->cursor;
    const auto dispatch_root_operation = [](ScriptRuntimeProperty property, const void *value) { script_runtime_root->set_property(property, (RuntimeGenericResourceNode *)(void *)value); };
    while(true)
    {
        const uint32_t property = parse_script_property_code(parser);
        if(property == SCRIPT_PARSE_END)
            break;
        switch(property)
        {
        case 1:
            parse_script_object_state(parser);
            break;

        case 2:
            parse_runtime_tree_link_0084(parser);
            break;

        case 3:
            parse_runtime_tree_link_007c(parser);
            break;

        case 4:
            parse_runtime_visual_object(parser);
            break;

        case 5:
            parse_runtime_tree_primary_resource_link(parser);
            break;

        case 6:
            parse_script_object_container(parser);
            break;

        case 7:
            parse_runtime_command_definition(parser);
            break;

        case 8:
            parse_runtime_named_node(parser);
            break;

        case 9:
            parse_runtime_tree_link_008c(parser);
            break;

        case 0x0a:
            create_conditional_runtime_tree(parser);
            break;

        case 0x0b:
        {
            int32_t value = parse_script_integer_expression(parser);
            ScriptRuntimeProperty property = ScriptRuntimeProperty::AVAILABLE_SCENE_TRANSITIONS;
            while(true)
            {
                if(value != SCRIPT_INTEGER_INVALID)
                    dispatch_root_operation(property, (void *)(intptr_t)value);
                uint32_t flag;
                do
                {
                    flag = parse_image_flag(parser);
                    if((int32_t)flag < 1)
                        break;
                    if(flag == 2)
                    {
                        value = parse_script_integer_expression(parser);
                        property = ScriptRuntimeProperty::PALETTE_TRANSITION_STEP;
                        goto dispatch_property_0b_value;
                    }
                } while(flag != 4);
                if((int32_t)flag < 1)
                    break;
                value = parse_script_integer_expression(parser);
                property = ScriptRuntimeProperty::RECTANGLE_TRANSITION_STEP_SIZE;
dispatch_property_0b_value:;
            }
            break;
        }
        case 0x0c:
            parse_runtime_tree_auxiliary_names(parser);
            break;

        case 0x0d:
        {
            set_runtime_generic_resource_position(parser->resource, parser->cursor);
            if(auto source = read_runtime_generic_resource_token(parser->resource, ';'))
            {
                const bool had_source = !source->empty();
                script_runtime_root->select_resource(*source);
                if(source->empty() && had_source)
                {
                    RuntimeTreeNode *jump = nullptr;
                    if((owner->flags & RUNTIME_TREE_SECTION_FALLBACK_ENABLED) != 0)
                        jump = find_and_create_runtime_tree_jump(parser, "source", property_cursor);
                    if(jump != nullptr)
                        return jump;
                    dispatch_root_operation(ScriptRuntimeProperty::MISSING_SOURCE, nullptr);
                    break;
                }
            }
            break;
        }
        case 0x0e:
        {
            if(create_runtime_tree_command(parser) != nullptr)
                break;
            RuntimeTreeNode *jump = nullptr;
            if((owner->flags & RUNTIME_TREE_SECTION_FALLBACK_ENABLED) != 0)
                jump = find_and_create_runtime_tree_jump(parser, "section", property_cursor);
            if(jump != nullptr)
                return jump;
            dispatch_root_operation(ScriptRuntimeProperty::MISSING_SECTION, nullptr);
            break;
        }
        case 0x0f:
        {
            const int32_t value = parse_script_integer_expression(parser);
            if(value == SCRIPT_INTEGER_INVALID)
                break;
            else
                dispatch_root_operation(ScriptRuntimeProperty::SHARED_VALUE, (void *)(intptr_t)value);
            break;
        }
        case 0x10:
            create_or_update_runtime_fixed_name_node(parser);
            break;

        case 0x20:
            if(auto language = parse_script_value_token(parser))
                script_runtime_root->language = std::move(*language);
            break;

        case 0x30:
            parse_runtime_tree_secondary_resource_link(parser);
            break;

        case 0x40:
            if(auto inventory_name = parse_script_value_token(parser))
                script_runtime_root->inventory_name = std::move(*inventory_name);
            break;

        case 0x50:
            apply_runtime_tree_image_flags(parser);
            break;

        case 0x60:
            owner->flags |= RUNTIME_TREE_SECTION_FALLBACK_ENABLED;
            break;

        case 0x70:
            owner->flags &= ~RUNTIME_TREE_SECTION_FALLBACK_ENABLED;
            break;

        case 0x80:
        {
            const int32_t value = parse_script_integer_expression(parser);
            if(value == SCRIPT_INTEGER_INVALID)
                break;
            else
                script_runtime_root->volume = (uint32_t)value;
            break;
        }
        case 0x90:
            set_runtime_generic_resource_position(parser->resource, parser->cursor);
            if(auto exception_text = read_runtime_generic_resource_token(parser->resource, ';'))
                script_runtime_root->exception_text = std::move(*exception_text);
            break;

        case 0xa0:
        {
            const int32_t value = parse_script_integer_expression(parser);
            if(value == SCRIPT_INTEGER_INVALID)
                break;
            else
                dispatch_root_operation(ScriptRuntimeProperty::RESOURCE_STREAM_RATE_BYTES_PER_MILLISECOND, (void *)(intptr_t)value);
            break;
        }
        case 0xb0:
            set_runtime_generic_resource_position(parser->resource, parser->cursor);
            if(auto names = read_runtime_generic_resource_token(parser->resource, ';'))
                script_runtime_root->default_auxiliary_names = std::move(*names);
            break;

        case 0xc0:
            if(owner->name == context->name)
            {
                if(auto class_name = parse_script_value_token(parser))
                    owner->class_name = std::move(*class_name);
                if(owner->class_name == "INVENTORY_PACK")
                    owner->flags |= RUNTIME_TREE_INVENTORY_PACK;
                if(owner->class_name == "COMMENT")
                {
                    owner->flags |= RUNTIME_TREE_COMMENT;
                    break;
                }
            }
            break;

        case 0xd0:
            dispatch_runtime_tree_section_command(parser);
            break;

        case 0xe0:
            set_runtime_generic_resource_position(parser->resource, parser->cursor);
            if(auto scratch_text = read_runtime_generic_resource_token(parser->resource, ';'))
                context->scratch_text = std::move(*scratch_text);
            break;

        case 0xf0:
            parse_runtime_tree_scene_link(parser);
            break;

        default:
            break;
        }
        property_cursor = parser->cursor;
    }

    if((owner->flags & RUNTIME_TREE_NO_INVENTORY) != 0)
        dispatch_root_operation(ScriptRuntimeProperty::BEGIN_NO_INVENTORY, nullptr);
    if((owner->flags & RUNTIME_TREE_SOURCE_DEFINED) != 0)
        dispatch_root_operation(ScriptRuntimeProperty::BEGIN_SUSPENDED_TRANSITION, nullptr);
    if((owner->flags & RUNTIME_TREE_NO_CONTROL) != 0)
        dispatch_root_operation(ScriptRuntimeProperty::BEGIN_PROPERTY_STATE, nullptr);
    if((owner->flags & RUNTIME_TREE_RESIDENT) != 0)
        add_runtime_tree_auxiliary_name(owner, context->parser.resource->name);
    for(RuntimeVisualObject *visual = script_runtime_root->visual_objects; visual != nullptr; visual = visual->next)
    {
        if((visual->flags & RUNTIME_VISUAL_PRIMARY) != 0)
        {
            owner->default_visual = (RuntimeVisualObject *)visual->identity;
            break;
        }
    }
    publish_runtime_tree_global_links(owner);

    return owner;
}


RuntimeTreeNode *create_runtime_tree_node(RuntimeGenericResourceNode *resource, void *parent_selector, std::string_view tree_name, std::string_view creation_text)
{
    RuntimeTreeNode *current = find_runtime_tree_node_by_identity(parent_selector);
    RuntimeGenericResourceNode *resolved_resource = find_runtime_generic_resource(resource);
    if(resolved_resource == nullptr)
        return nullptr;

    RuntimeTreeNode *root = nullptr;
    RuntimeTreeNode *last = nullptr;
    if(current == nullptr)
    {
        void *existing = find_runtime_tree_root_identity_by_name(tree_name);
        if(existing != nullptr)
            return (RuntimeTreeNode *)existing;
        last = script_runtime_root->runtime_tree;
    }
    else
    {
        root = find_runtime_tree_ancestor_root(current);
        void *existing = find_runtime_tree_descendant_identity_by_name(root, tree_name);
        if(existing != nullptr)
            return (RuntimeTreeNode *)existing;
        last = current->child;
    }
    while(last != nullptr && last->next != nullptr)
        last = last->next;

    const std::string_view text((const char *)resolved_resource->resource_data, resolved_resource->resource_metadata);
    const auto start_offset = find_script_section(tree_name, text);
    if(!start_offset)
        return nullptr;
    if(auto class_name = find_script_property_value("class", text, *start_offset))
    {
        if(*class_name == "TEMPLATE")
            return nullptr;
        if(current == nullptr)
        {
            for(RuntimeTreeNode *node = script_runtime_root->runtime_tree; node != nullptr; node = node->next)
                if(node->class_name == *class_name)
                    return nullptr;
        }
        else
        {
            for(RuntimeTreeNode *node = begin_runtime_tree_enumeration(root); node != nullptr; node = get_next_runtime_tree_node(root))
                if(node->class_name == *class_name)
                    return nullptr;
        }
    }

    auto *node = add_owned_object(script_runtime_root->ownership.trees);
    node->name = tree_name;
    node->identity = node;
    constexpr auto root_parent_selector = (intptr_t)-1;
    if(parent_selector == (void *)root_parent_selector)
        node->parent = (RuntimeTreeNode *)root_parent_selector;
    else
        node->parent = current;
    RuntimeTreeParserContext *context = find_or_create_runtime_tree_parser_context(node, tree_name, resolved_resource, *start_offset, creation_text);

    if(parent_selector == (void *)root_parent_selector)
    {
        if(script_runtime_root->runtime_tree != nullptr)
        {
            script_runtime_root->runtime_tree->previous = node;
            node->next = script_runtime_root->runtime_tree;
        }
        script_runtime_root->runtime_tree = node;
    }
    else if(last != nullptr)
    {
        last->next = node;
        node->previous = last;
    }
    else if(current != nullptr)
    {
        current->child = node;
    }
    else
    {
        script_runtime_root->runtime_tree = node;
    }

    return dispatch_runtime_tree_parser(context);
}


RuntimeTreeNode *find_and_create_runtime_tree_jump(ScriptParserState *parser, std::string_view target, uint32_t success_cursor)
{
    RuntimeTreeNode *result = nullptr;
    uint32_t saved_cursor = parser->cursor;
    for(;;)
    {
        uint32_t property = parse_script_property_code(parser);
        if(property == 0x70)
        {
            auto resource_name = parse_script_value_token(parser);
            if(resource_name && *resource_name == target)
            {
                add_default_runtime_tree_auxiliary_names(parser->owner);
                resource_name = parse_script_value_token(parser);
                if(resource_name)
                {
                    auto tree_name = parse_script_value_token(parser);
                    RuntimeGenericResourceNode *resource;
                    if(!tree_name)
                    {
                        tree_name = *resource_name;
                        resource = parser->resource;
                    }
                    else
                    {
                        resource = find_or_load_runtime_generic_resource(*resource_name);
                    }
                    result = create_runtime_tree_node(resource, nullptr, *tree_name, {});
                }
                break;
            }
        }
        if(property == SCRIPT_PARSE_END)
            break;
    }
    parser->cursor = result == nullptr ? saved_cursor : success_cursor;

    return result;
}


void reset_runtime_tree_parser_context_recursive(ScriptParserState *parser)
{
    parser->cursor = parser->start_offset;
    for(;;)
    {
        uint32_t property = parse_script_property_code(parser);
        if(property == SCRIPT_PARSE_END)
            return;
        if(property == 10)
        {
            RuntimeTreeNode *included = update_conditional_runtime_tree(parser);
            if(included != nullptr)
                for(RuntimeTreeParserContext *context = included->parser_contexts; context != nullptr; context = context->next)
                    reset_runtime_tree_parser_context_recursive(&context->parser);
        }
    }
}


void reset_runtime_tree_parser_contexts(void *identity)
{
    RuntimeTreeNode *node = find_runtime_tree_node_by_identity(identity);
    if(node != nullptr)
        for(RuntimeTreeParserContext *context = node->parser_contexts; context != nullptr; context = context->next)
            reset_runtime_tree_parser_context_recursive(&context->parser);
}


RuntimeTreeNode *dispatch_runtime_tree_section(void *resource_identity, void *node_identity, std::string_view section_name, std::string_view creation_text)
{
    RuntimeTreeNode *node = find_runtime_tree_node_by_identity(node_identity);
    if(node == nullptr)
        return nullptr;
    RuntimeGenericResourceNode *resource = find_runtime_generic_resource(resource_identity);
    if(resource == nullptr)
        return nullptr;
    const auto start_offset = find_script_section(section_name, std::string_view((const char *)resource->resource_data, resource->resource_metadata));
    if(!start_offset)
        return nullptr;
    RuntimeTreeParserContext *context = find_or_create_runtime_tree_parser_context(node, section_name, resource, *start_offset, creation_text);

    return dispatch_runtime_tree_parser(context);
}


void add_runtime_tree_auxiliary_name(RuntimeTreeNode *owner, std::string_view name)
{
    for(RuntimeTreeAuxiliaryNode *node = owner->auxiliary_head; node != nullptr; node = node->next)
        if(node->name == name)
            return;
    auto *node = add_owned_object(script_runtime_root->ownership.auxiliary_nodes);
    const std::string resource_name(name);
    void *resource_data = nullptr;
    uint32_t metadata = 0;
    script_runtime_root->load_resource(resource_name, &resource_data, &metadata);
    if(resource_data == nullptr)
    {
        remove_owned_object(script_runtime_root->ownership.auxiliary_nodes, node);
        return;
    }
    node->name = name;
    node->identity = node;
    node->next = owner->auxiliary_head;
    owner->auxiliary_head = node;
}


uint32_t parse_runtime_tree_auxiliary_names(ScriptParserState *parser)
{
    while(auto name = parse_script_value_token(parser))
        add_runtime_tree_auxiliary_name(parser->owner, *name);

    return 0;
}


uint32_t add_default_runtime_tree_auxiliary_names(RuntimeTreeNode *owner)
{
    const std::string_view text = script_runtime_root->default_auxiliary_names;
    if(text.empty())
        return 0;
    size_t offset = 0;
    uint32_t result = 0;
    while(offset < text.size())
    {
        while(offset < text.size() && text[offset] == ' ')
            ++offset;
        const size_t start = offset;
        while(offset < text.size() && text[offset] != ' ')
            ++offset;
        if(offset != start)
        {
            result = 1;
            add_runtime_tree_auxiliary_name(owner, text.substr(start, offset - start));
        }
    }

    return result;
}


void release_runtime_tree_auxiliary_nodes(RuntimeTreeNode *owner)
{
    while(owner->auxiliary_head != nullptr)
    {
        RuntimeTreeAuxiliaryNode *node = owner->auxiliary_head;
        owner->auxiliary_head = node->next;
        script_runtime_root->release_resource(node->name);
        remove_owned_object(script_runtime_root->ownership.auxiliary_nodes, node);
    }
}



std::vector<std::unique_ptr<RuntimeTreeSceneLink>> &runtime_tree_link_owners(RuntimeTreeSceneLink *)
{
    return script_runtime_root->ownership.scene_links;
}


std::vector<std::unique_ptr<RuntimeTreePrimaryResourceLink>> &runtime_tree_link_owners(RuntimeTreePrimaryResourceLink *)
{
    return script_runtime_root->ownership.primary_resource_links;
}


std::vector<std::unique_ptr<RuntimeTreeSecondaryResourceLink>> &runtime_tree_link_owners(RuntimeTreeSecondaryResourceLink *)
{
    return script_runtime_root->ownership.secondary_resource_links;
}


std::vector<std::unique_ptr<RuntimeTreeLink7C>> &runtime_tree_link_owners(RuntimeTreeLink7C *)
{
    return script_runtime_root->ownership.links_007c;
}


std::vector<std::unique_ptr<RuntimeTreeLink84>> &runtime_tree_link_owners(RuntimeTreeLink84 *)
{
    return script_runtime_root->ownership.links_0084;
}


std::vector<std::unique_ptr<RuntimeTreeLink8C>> &runtime_tree_link_owners(RuntimeTreeLink8C *)
{
    return script_runtime_root->ownership.links_008c;
}


// Frees the inclusive head-through-tail range.
template<typename Link>
void free_runtime_tree_link_range(Link *head, Link *tail)
{
    for(Link *link = head; link != nullptr;)
    {
        Link *next = link->next;
        const bool last = link == tail;
        remove_owned_object(runtime_tree_link_owners(link), link);
        if(last)
            break;
        link = next;
    }
}

// Updates the tail or head link after removal.
template<typename Link>
void route_runtime_tree_global_link(Link *&head, Link *tail, Link *value)
{
    if(tail == nullptr)
        head = value;
    else
        tail->next = value;
}


void update_runtime_tree_global_links(RuntimeTreeNode *removed, RuntimeTreeNode *replacement)
{
    if(removed->parent != nullptr)
        return;
    route_runtime_tree_global_link(script_runtime_root->global_scene_links, script_runtime_root->global_scene_link_tail, replacement == nullptr ? nullptr : replacement->scene_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_secondary_resource_links, script_runtime_root->global_secondary_resource_link_tail,
        replacement == nullptr ? nullptr : replacement->secondary_resource_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_primary_resource_links, script_runtime_root->global_primary_resource_link_tail,
        replacement == nullptr ? nullptr : replacement->primary_resource_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_0084_head, script_runtime_root->global_link_0084_tail, replacement == nullptr ? nullptr : replacement->link_0084_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_008c_head, script_runtime_root->global_link_008c_tail, replacement == nullptr ? nullptr : replacement->link_008c_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_007c_head, script_runtime_root->global_link_007c_tail, replacement == nullptr ? nullptr : replacement->link_007c_head);
    route_runtime_tree_global_link(script_runtime_root->containers, script_runtime_root->container_tail, replacement == nullptr ? nullptr : replacement->container_head);
}


void publish_runtime_tree_global_links(RuntimeTreeNode *node)
{
    if(node->parent != nullptr)
    {
        if(node->parent == (RuntimeTreeNode *)(intptr_t)-1)
        {
            if(node->scene_link_tail != nullptr)
                script_runtime_root->global_scene_link_tail = node->scene_link_tail;
            if(node->secondary_resource_link_tail != nullptr)
                script_runtime_root->global_secondary_resource_link_tail = node->secondary_resource_link_tail;
            if(node->primary_resource_link_tail != nullptr)
                script_runtime_root->global_primary_resource_link_tail = node->primary_resource_link_tail;
            if(node->link_0084_tail != nullptr)
                script_runtime_root->global_link_0084_tail = node->link_0084_tail;
            if(node->link_008c_tail != nullptr)
                script_runtime_root->global_link_008c_tail = node->link_008c_tail;
            if(node->link_007c_tail != nullptr)
                script_runtime_root->global_link_007c_tail = node->link_007c_tail;
            if(node->container_tail != nullptr)
                script_runtime_root->container_tail = node->container_tail;
        }
        return;
    }
    route_runtime_tree_global_link(script_runtime_root->global_scene_links, script_runtime_root->global_scene_link_tail, node->scene_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_secondary_resource_links, script_runtime_root->global_secondary_resource_link_tail, node->secondary_resource_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_primary_resource_links, script_runtime_root->global_primary_resource_link_tail, node->primary_resource_link_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_0084_head, script_runtime_root->global_link_0084_tail, node->link_0084_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_008c_head, script_runtime_root->global_link_008c_tail, node->link_008c_head);
    route_runtime_tree_global_link(script_runtime_root->global_link_007c_head, script_runtime_root->global_link_007c_tail, node->link_007c_head);
    route_runtime_tree_global_link(script_runtime_root->containers, script_runtime_root->container_tail, node->container_head);
}


void append_script_runtime_flags(std::string &buffer, uint32_t flags)
{
    if(flags == 0)
        return;
    append_script_text_property(buffer, 0x50);
    while((flags & (SCRIPT_RUNTIME_NO_PALETTE_ADJUSTMENT | SCRIPT_RUNTIME_NO_SAVE | SCRIPT_RUNTIME_COMMENTS_SUPPRESSED)) != 0)
    {
        if((flags & SCRIPT_IMAGE_NO_PALETTE) != 0)
        {
            flags &= ~SCRIPT_RUNTIME_NO_PALETTE_ADJUSTMENT;
            append_script_text_delimiter(buffer, "PAL_NOADJUST", ' ');
        }
        if((flags & SCRIPT_RUNTIME_COMMENTS_SUPPRESSED) != 0)
        {
            flags &= ~SCRIPT_RUNTIME_COMMENTS_SUPPRESSED;
            append_script_text_delimiter(buffer, "NOCOMMENT", ' ');
        }
        if((flags & SCRIPT_RUNTIME_NO_SAVE) != 0)
        {
            flags &= ~SCRIPT_RUNTIME_NO_SAVE;
            append_script_text_delimiter(buffer, "NOSAVE", ' ');
        }
    }
    end_script_text_statement(buffer);
}


void serialize_runtime_tree_sections(std::string &buffer)
{
    if(script_runtime_root == nullptr || script_runtime_root->runtime_tree == nullptr)
        return;
    append_script_text_delimiter(buffer, {}, '\r');
    append_script_text_delimiter(buffer, {}, '\n');
    for(RuntimeTreeNode *node = script_runtime_root->runtime_tree; node != nullptr; node = node->next)
    {
        RuntimeTreeParserContext *context = find_existing_runtime_tree_parser_context(node, node->name);
        if(context != nullptr)
        {
            append_script_text_property(buffer, 0xe);
            append_script_text_delimiter(buffer, context->parser.resource->name, ':');
            append_script_text_delimiter(buffer, node->name, ' ');
            if(node->parent == (RuntimeTreeNode *)(intptr_t)-1)
                append_script_text_scope(buffer, 0x200000);
            end_script_text_statement(buffer);
        }
    }
}


void serialize_runtime_language(std::string &buffer)
{
    if(script_runtime_root == nullptr)
        return;
    if(!script_runtime_root->language.empty())
    {
        append_script_text_property(buffer, 0x20);
        append_script_text_delimiter(buffer, script_runtime_root->language, ' ');
        end_script_text_statement(buffer);
    }
}


void serialize_runtime_fixed_name_nodes(std::string &buffer)
{
    if(script_runtime_root == nullptr || script_runtime_root->fixed_name_nodes == nullptr)
        return;
    append_script_text_delimiter(buffer, {}, '\r');
    append_script_text_delimiter(buffer, {}, '\n');
    for(RuntimeFixedNameListNode *node = script_runtime_root->fixed_name_nodes; node != nullptr; node = node->next)
    {
        append_script_text_property(buffer, 0x10, node->name);
        append_script_text_scope(buffer, 0x1000000);
        append_script_text_delimiter(buffer, node->serialized_value, ' ');
        end_script_text_statement(buffer);
    }
}


const std::string *serialize_current_runtime_state()
{
    if(script_runtime_root == nullptr)
        return nullptr;

    std::string &buffer = script_runtime_root->serialized_script;
    buffer.clear();
    begin_script_text_document(buffer);

    uint32_t property_value = 0;
    script_runtime_root->get_property(ScriptRuntimeProperty::SHARED_VALUE, nullptr, &property_value);
    append_script_text_property(buffer, 0x0f);
    append_script_text_integer(buffer, property_value, ' ');
    end_script_text_statement(buffer);

    script_runtime_root->get_property(ScriptRuntimeProperty::RESOURCE_STREAM_RATE_BYTES_PER_MILLISECOND, nullptr, &property_value);
    append_script_text_property(buffer, 0xa0);
    append_script_text_integer(buffer, property_value, ' ');
    end_script_text_statement(buffer);

    script_runtime_root->get_property(ScriptRuntimeProperty::AVAILABLE_SCENE_TRANSITIONS, nullptr, &property_value);
    append_script_text_property(buffer, 0x0b);
    append_script_text_integer(buffer, property_value, ' ');

    script_runtime_root->get_property(ScriptRuntimeProperty::PALETTE_TRANSITION_STEP, nullptr, &property_value);
    append_script_text_delimiter(buffer, "PALFADE", ':');
    append_script_text_integer(buffer, property_value, ' ');

    script_runtime_root->get_property(ScriptRuntimeProperty::RECTANGLE_TRANSITION_STEP_SIZE, nullptr, &property_value);
    append_script_text_delimiter(buffer, "FRAMEFADE", ':');
    append_script_text_integer(buffer, property_value, ' ');
    end_script_text_statement(buffer);

    serialize_runtime_language(buffer);
    append_script_runtime_flags(buffer, script_runtime_root->flags | SCRIPT_RUNTIME_NO_SAVE);
    append_script_runtime_flags(buffer, script_runtime_root->palette_flags);

    if(script_runtime_root->volume != 0)
    {
        append_script_text_property(buffer, 0x80);
        append_script_text_integer(buffer, script_runtime_root->volume, ' ');
        end_script_text_statement(buffer);
    }
    if(!script_runtime_root->default_auxiliary_names.empty())
    {
        append_script_text_property(buffer, 0xb0, script_runtime_root->default_auxiliary_names);
        end_script_text_statement(buffer);
    }
    if(!script_runtime_root->exception_text.empty())
    {
        append_script_text_property(buffer, 0x90, script_runtime_root->exception_text);
        end_script_text_statement(buffer);
    }
    if(!script_runtime_root->inventory_name.empty())
    {
        append_script_text_property(buffer, 0x40, script_runtime_root->inventory_name);
        end_script_text_statement(buffer);
    }

    append_script_text_property(buffer, 0x0d, script_runtime_root->get_resource_path());
    end_script_text_statement(buffer);

    serialize_runtime_visual_objects(buffer);
    serialize_runtime_fixed_name_nodes(buffer);
    serialize_runtime_command_definitions(buffer);
    serialize_script_object_states(buffer);
    serialize_runtime_named_nodes(buffer);

    if(!script_runtime_root->exception_text.empty())
    {
        append_script_text_delimiter(buffer, {}, '\r');
        append_script_text_delimiter(buffer, {}, '\n');
        append_script_text_property(buffer, 0x60);
        append_script_text_delimiter(buffer, {}, ';');
    }
    serialize_runtime_tree_sections(buffer);
    if(!script_runtime_root->exception_text.empty())
    {
        append_script_text_property(buffer, 0x70, script_runtime_root->exception_text);
        end_script_text_statement(buffer);
    }

    append_script_text_delimiter(buffer, {}, '\r');
    append_script_text_delimiter(buffer, {}, '\n');
    RuntimeTreeNode *owner = find_runtime_tree_tail();
    if(owner != nullptr)
    {
        RuntimeTreeParserContext *context = find_existing_runtime_tree_parser_context(owner, owner->name);
        if(context != nullptr)
        {
            append_script_text_property(buffer, 3, "e_START");
            append_script_text_preload_directive(buffer, 0x50000000);
            append_script_text_delimiter(buffer, context->parser.resource->name, ':');
            append_script_text_delimiter(buffer, owner->name, ' ');
            end_script_text_statement(buffer);
        }
    }
    end_script_text_document(buffer);

    return &buffer;
}


RuntimeTreeNode *destroy_runtime_tree_node(void *identity, void *replacement_identity)
{
    RuntimeTreeNode *node = find_runtime_tree_node_by_identity(identity);
    RuntimeTreeNode *replacement = find_runtime_tree_node_by_identity(replacement_identity);
    if(node == nullptr)
        return replacement;
    if((node->flags & RUNTIME_TREE_ACTIVE) != 0)
        script_runtime_root->set_property(ScriptRuntimeProperty::DESTROY_TREE, (RuntimeGenericResourceNode *)node);
    if(replacement != nullptr && replacement->parent == node)
    {
        // PRELOAD creates the replacement as a child, while teardown subsequently reuses it after recursively freeing the parent's children.
        // Detach and promote that explicitly selected replacement so modern heap reclamation cannot invalidate the new active tree.
        RuntimeTreeNode *replacement_previous = nullptr;
        RuntimeTreeNode *child = node->child;
        while(child != nullptr && child != replacement)
        {
            replacement_previous = child;
            child = child->next;
        }
        if(child == replacement)
        {
            if(replacement_previous == nullptr)
                node->child = replacement->next;
            else
                replacement_previous->next = replacement->next;
            if(replacement->next != nullptr)
                replacement->next->previous = replacement_previous;

            RuntimeTreeNode *next = node->next;
            replacement->parent = node->parent;
            replacement->previous = node->previous;
            replacement->next = next;
            node->next = replacement;

            // The replacement was parsed while the removed parent remained in the global lists. Rebind its zone-qualified events away from the matching parent
            // zones.
            for(RuntimeTreeLink7C *event_link = replacement->link_007c_head; event_link != nullptr; event_link = event_link->next)
            {
                RuntimeTreeLink84 *removed_zone = node->link_0084_head;
                while(removed_zone != nullptr && removed_zone != event_link->zone_link)
                {
                    if(removed_zone == node->link_0084_tail)
                    {
                        removed_zone = nullptr;
                        break;
                    }
                    removed_zone = removed_zone->next;
                }
                if(removed_zone != nullptr)
                {
                    for(RuntimeTreeLink84 *replacement_zone = replacement->link_0084_head; replacement_zone != nullptr; replacement_zone = replacement_zone->next)
                    {
                        if(replacement_zone->name == removed_zone->name)
                        {
                            event_link->zone_link = replacement_zone;
                            break;
                        }
                        if(replacement_zone == replacement->link_0084_tail)
                            break;
                    }
                }
                if(event_link == replacement->link_007c_tail)
                    break;
            }
        }
    }
    for(RuntimeTreeNode *child = node->child; child != nullptr;)
    {
        RuntimeTreeNode *next = child->next;
        destroy_runtime_tree_node(child->identity, nullptr);
        child = next;
    }
    RuntimeTreeNode *parent = find_runtime_tree_node_by_identity(node->parent);
    if(node->scene_link_tail != nullptr)
    {
        remove_runtime_tree_scene_link_range(node->parent, node);
        free_runtime_tree_link_range(node->scene_link_head, node->scene_link_tail);
    }
    if(node->secondary_resource_link_tail != nullptr)
    {
        remove_runtime_tree_secondary_resource_link_range(node->parent, node);
        free_runtime_tree_link_range(node->secondary_resource_link_head, node->secondary_resource_link_tail);
    }
    if(node->primary_resource_link_tail != nullptr)
    {
        remove_runtime_tree_primary_resource_link_range(node->parent, node);
        free_runtime_tree_link_range(node->primary_resource_link_head, node->primary_resource_link_tail);
    }
    if(node->link_007c_tail != nullptr)
    {
        remove_runtime_tree_link_007c_range(node->parent, node);
        free_runtime_tree_link_range(node->link_007c_head, node->link_007c_tail);
    }
    if(node->link_0084_tail != nullptr)
    {
        remove_runtime_tree_link_0084_range(node->parent, node);
        free_runtime_tree_link_range(node->link_0084_head, node->link_0084_tail);
    }
    if(node->link_008c_tail != nullptr)
    {
        remove_runtime_tree_link_008c_range(node->parent, node);
        free_runtime_tree_link_range(node->link_008c_head, node->link_008c_tail);
    }
    if(node->container_tail != nullptr)
    {
        remove_script_object_container_range(node->parent, node);
        for(ScriptObjectContainer *container = node->container_head; container != nullptr;)
        {
            ScriptObjectContainer *next = container->next;
            destroy_script_object_container(container);
            if(container == node->container_tail)
                break;
            container = next;
        }
    }
    release_runtime_tree_auxiliary_nodes(node);
    release_runtime_tree_parser_contexts(node);
    if((node->flags & RUNTIME_TREE_NO_INVENTORY) != 0)
        script_runtime_root->set_property(ScriptRuntimeProperty::END_NO_INVENTORY, nullptr);
    if((node->flags & RUNTIME_TREE_SOURCE_DEFINED) != 0)
        script_runtime_root->set_property(ScriptRuntimeProperty::END_SUSPENDED_TRANSITION, nullptr);
    if((node->flags & RUNTIME_TREE_NO_CONTROL) != 0)
        script_runtime_root->set_property(ScriptRuntimeProperty::END_PROPERTY_STATE, nullptr);
    if(replacement != nullptr && (replacement->flags & RUNTIME_TREE_SECTION_FALLBACK_ENABLED) != 0)
    {
        RuntimeTreeParserContext *context = find_existing_runtime_tree_parser_context(replacement, replacement->name);
        if(context != nullptr)
            replacement = dispatch_runtime_tree_parser(context);
    }
    update_runtime_tree_global_links(node, replacement);
    if(node->previous == nullptr)
        if(parent == nullptr)
            script_runtime_root->runtime_tree = node->next;
        else
            parent->child = node->next;
    else
        node->previous->next = node->next;
    if(node->next != nullptr)
        node->next->previous = node->previous;
    remove_owned_object(script_runtime_root->ownership.trees, node);

    return replacement;
}


RuntimeTreeNode *find_runtime_tree_node(RuntimeTreeNode *root, void *identity)
{
    while(root != nullptr)
    {
        if(root->identity == identity)
            return root;
        RuntimeTreeNode *result = nullptr;
        if(root->child != nullptr)
            result = find_runtime_tree_node(root->child, identity);
        if(result != nullptr)
            return result;
        root = root->next;
    }

    return nullptr;
}


RuntimeTreeNode *find_runtime_tree_node_by_identity(void *identity)
{
    return find_runtime_tree_node(script_runtime_root->runtime_tree, identity);
}


void *find_last_runtime_tree_scene_link(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            void *result = find_last_runtime_tree_scene_link(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->scene_link_tail;
}


void *find_last_runtime_tree_secondary_resource_link(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            void *result = find_last_runtime_tree_secondary_resource_link(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->secondary_resource_link_tail;
}


void *find_last_runtime_tree_primary_resource_link(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            void *result = find_last_runtime_tree_primary_resource_link(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->primary_resource_link_tail;
}


void *find_last_runtime_scene_link_by_identity(void *identity)
{
    RuntimeTreeNode *root = find_runtime_tree_node(script_runtime_root->runtime_tree, identity);

    return root == nullptr ? nullptr : find_last_runtime_tree_scene_link(root);
}


void *find_last_runtime_primary_resource_link_by_identity(void *identity)
{
    RuntimeTreeNode *root = find_runtime_tree_node(script_runtime_root->runtime_tree, identity);

    return root == nullptr ? nullptr : find_last_runtime_tree_primary_resource_link(root);
}


void *find_last_runtime_secondary_resource_link_by_identity(void *identity)
{
    RuntimeTreeNode *root = find_runtime_tree_node(script_runtime_root->runtime_tree, identity);

    return root == nullptr ? nullptr : find_last_runtime_tree_secondary_resource_link(root);
}


uint32_t parse_runtime_command_definition(ScriptParserState *parser)
{
    uint32_t &count = script_runtime_root->command_definition_count;
    RuntimeCommandDefinition *definitions = script_runtime_root->command_definitions;
    const uint32_t original_count = count;
    if(original_count > 0x1f)
        return 0;

    auto name = parse_script_value_token(parser);
    if(!name)
        return 0;

    uint32_t index = 0;
    while(index < original_count && definitions[index].name != *name)
        ++index;
    if(index == original_count)
        definitions[index].name = *name;

    for(;;)
    {
        uint32_t code = parse_script_scope_code(parser);
        if(code == 0x0a000000)
        {
            code = parse_image_flag(parser);
            if(code == SCRIPT_PARSE_END)
                break;
            definitions[index].flags |= code;
        }
        else if(code == 0x0d000000)
        {
            name = parse_script_value_token(parser);
            if(!name)
                break;
            for(RuntimeVisualObject *object = script_runtime_root->visual_objects; object != nullptr; object = object->next)
            {
                if(object->name == *name)
                {
                    definitions[index].visual_object = object;
                    break;
                }
            }
        }
        if(code == SCRIPT_PARSE_END)
            break;
    }

    ++count;

    return count;
}


void append_dual_image_flag(std::string &buffer, uint32_t flags)
{
    if(flags != 0 && (flags & SCRIPT_IMAGE_DOUBLE_SIZE) != 0)
    {
        append_script_text_scope(buffer, 0x0a000000);
        buffer += "DUAL ";
    }
}


void serialize_runtime_command_definitions(std::string &buffer)
{
    if(script_runtime_root == nullptr)
        return;
    const uint32_t count = script_runtime_root->command_definition_count;
    const RuntimeCommandDefinition *definitions = script_runtime_root->command_definitions;
    if(count != 0)
    {
        append_script_text_delimiter(buffer, {}, '\r');
        append_script_text_delimiter(buffer, {}, '\n');
    }
    for(uint32_t index = 0; index < count; ++index)
    {
        append_script_text_property(buffer, 7, definitions[index].name);
        if(definitions[index].visual_object != nullptr)
        {
            append_script_text_scope(buffer, 0x0d000000);
            append_script_text_delimiter(buffer, definitions[index].visual_object->name, ' ');
        }
        append_dual_image_flag(buffer, definitions[index].flags);
        end_script_text_statement(buffer);
    }
}


void clear_runtime_command_definitions()
{
    if(script_runtime_root != nullptr)
    {
        script_runtime_root->command_definition_count = 0;
        for(RuntimeCommandDefinition &definition : script_runtime_root->command_definitions)
            definition = {};
        if(runtime_scene_slots != (RuntimeSceneSlot *)script_runtime_root->command_definitions)
            for(uint32_t index = 0; index < 32; ++index)
                runtime_scene_slots[index] = {};
    }
}


uint32_t parse_runtime_tree_scene_link(ScriptParserState *parser)
{
    RuntimeTreeNode *node = parser->owner;
    auto name = parse_script_value_token(parser);
    if(!name)
        return 0;
    auto *link = add_owned_object(script_runtime_root->ownership.scene_links);
    link->name = std::move(*name);
    link->identity = link;
    for(;;)
    {
        uint32_t code = parse_script_scope_code(parser);
        if(code == 0x02000000)
        {
            const int32_t left = parse_script_integer_expression(parser);
            if(left != SCRIPT_INTEGER_INVALID)
                link->x = left;
            const int32_t top = parse_script_integer_expression(parser);
            if(top != SCRIPT_INTEGER_INVALID)
                link->y = top;
            const int32_t right = parse_script_integer_expression(parser);
            if(right != SCRIPT_INTEGER_INVALID)
                link->width = right - link->x + 1;
            const int32_t bottom = parse_script_integer_expression(parser);
            if(bottom != SCRIPT_INTEGER_INVALID)
                link->height = bottom - link->y + 1;
            code = (uint32_t)bottom;
        }
        else if(code == 0x00040000)
        {
            code = (uint32_t)parse_script_integer_expression(parser);
            if(code != SCRIPT_INTEGER_INVALID)
                link->z = code;
        }
        else if(code == 0x0a000000)
        {
            code = parse_image_flag(parser);
            if(code == 2 || code == 0x20 || code == 0x02000000 || code == 0x04000000)
                link->flags |= code;
        }
        else if(code == 0x0b000000)
        {
            const int32_t x = parse_script_integer_expression(parser);
            if(x != SCRIPT_INTEGER_INVALID)
                link->x = x;
            const int32_t y = parse_script_integer_expression(parser);
            if(y != SCRIPT_INTEGER_INVALID)
                link->y = y;
            const int32_t width = parse_script_integer_expression(parser);
            if(width != SCRIPT_INTEGER_INVALID)
                link->width = width;
            const int32_t height = parse_script_integer_expression(parser);
            if(height != SCRIPT_INTEGER_INVALID)
                link->height = height;
            code = (uint32_t)height;
        }
        if(code == SCRIPT_PARSE_END)
        {
            if(node->scene_link_tail == nullptr)
            {
                link->next = node->scene_link_head;
                node->scene_link_head = link;
                insert_runtime_tree_scene_link(node, link);
            }
            else
            {
                link->next = node->scene_link_tail->next;
                node->scene_link_tail->next = link;
            }
            node->scene_link_tail = link;
            return 0;
        }
    }
}


uint32_t parse_runtime_tree_secondary_resource_link(ScriptParserState *parser)
{
    RuntimeTreeNode *node = parser->owner;
    auto name = parse_script_value_token(parser);
    if(!name)
        return 0;
    auto *link = add_owned_object(script_runtime_root->ownership.secondary_resource_links);
    link->name = std::move(*name);
    link->identity = link;
    uint32_t code;
    do
    {
        code = parse_script_scope_code(parser);
        if(code == 0x01000000)
            parse_script_file_value(parser, link->file_name, nullptr);
    } while(code != SCRIPT_PARSE_END);
    if(node->secondary_resource_link_tail == nullptr)
    {
        link->next = node->secondary_resource_link_head;
        node->secondary_resource_link_head = link;
        insert_runtime_tree_secondary_resource_link(node, link);
    }
    else
    {
        link->next = node->secondary_resource_link_tail->next;
        node->secondary_resource_link_tail->next = link;
    }
    node->secondary_resource_link_tail = link;
    if((node->flags & RUNTIME_TREE_RESIDENT) != 0)
        add_runtime_tree_auxiliary_name(node, link->file_name);

    return 0;
}


uint32_t parse_runtime_tree_primary_resource_link(ScriptParserState *parser)
{
    RuntimeTreeNode *node = parser->owner;
    auto value = parse_script_value_token(parser);
    if(!value)
        return 0;
    bool expand_list = false;
    bool invert_no_palette = false;
    std::string list_name;
    auto *link = add_owned_object(script_runtime_root->ownership.primary_resource_links);
    link->identifier = *value;
    link->identity = link;
    link->ratio_x = 1;
    link->ratio_y = 1;
    if((script_runtime_root->flags & SCRIPT_RUNTIME_PLANS_INACTIVE) != 0 && node->parent == (RuntimeTreeNode *)-1)
        link->flags |= RUNTIME_PRIMARY_RESOURCE_REFRESH_PENDING;
    link->image_flags |= script_runtime_root->palette_flags;
    for(;;)
    {
        uint32_t code = parse_script_scope_code(parser);
        if(code == 0x00050000)
        {
            if(value = parse_script_value_token(parser))
            {
                RuntimeTreeSceneLink *scene = find_global_runtime_tree_scene_link_by_name(*value);
                if(scene != nullptr)
                    link->source_value = scene->z;
            }
        }
        else if(code == 0x00060000)
        {
            invert_no_palette = true;
        }
        else if(code == 0x00100000)
        {
            expand_list = true;
            value = parse_script_value_token(parser);
            if(value)
                list_name = *value;
            code = value ? 0 : SCRIPT_PARSE_END;
        }
        else if(code == 0x00300000)
        {
            const int32_t ratio_x = parse_script_integer_expression(parser);
            if(ratio_x != SCRIPT_INTEGER_INVALID)
                link->ratio_x = (uint32_t)ratio_x;
            code = (uint32_t)parse_script_integer_expression(parser);
            if(code != SCRIPT_INTEGER_INVALID)
                link->ratio_y = code;
        }
        else if(code == 0x00900000)
        {
            code = (uint32_t)parse_script_integer_expression(parser);
            if(code != SCRIPT_INTEGER_INVALID)
                link->loop_count = code;
        }
        else if(code == 0x00e00000)
        {
            if(value = parse_script_value_token(parser))
                link->secondary_link = find_global_runtime_tree_secondary_resource_link_by_name(*value);
        }
        else if(code == 0x00f00000)
        {
            if(value = parse_script_value_token(parser))
                link->fixed_name_node = find_runtime_fixed_name_list_node(*value);
        }
        else if(code == 0x01000000)
        {
            std::string file_name;
            if(parse_script_file_value(parser, file_name, nullptr) != SCRIPT_PARSE_END && link->file_name != file_name)
            {
                link->previous_resource_identity = link->resource_identity;
                link->resource_identity = nullptr;
                link->file_name = std::move(file_name);
            }
        }
        else if(code == 0x0a000000)
        {
            code = parse_image_flag(parser);
            if(code == 0x00200000)
            {
                link->ratio_x = 2;
                link->ratio_y = 2;
            }
            else if(code == 0x01000000)
            {
                link->flags |= RUNTIME_RESOURCE_NO_CLOSE;
            }
            else
            {
                link->image_flags |= code;
            }
        }
        else if(code == 0x0b000000)
        {
            const int32_t x = parse_script_integer_expression(parser);
            if(x != SCRIPT_INTEGER_INVALID)
                link->x = x;
            const int32_t y = parse_script_integer_expression(parser);
            if(y != SCRIPT_INTEGER_INVALID)
                link->y = y;
            const int32_t width = parse_script_integer_expression(parser);
            if(width != SCRIPT_INTEGER_INVALID)
                link->width = (uint32_t)width;
            code = (uint32_t)parse_script_integer_expression(parser);
            if(code != SCRIPT_INTEGER_INVALID)
                link->height = code;
        }
        else if(code == SCRIPT_SCOPE_CONTAINER_CONDITION)
        {
            value = parse_script_value_token(parser);
            if(!value)
                break;
            if(!script_object_container_state_matches_by_name(*value))
            {
                remove_owned_object(script_runtime_root->ownership.primary_resource_links, link);
                return 0;
            }
        }
        if(code == SCRIPT_PARSE_END)
            break;
    }
    if(invert_no_palette)
        link->image_flags ^= SCRIPT_IMAGE_NO_PALETTE;
    if(!expand_list)
    {
        if(node->primary_resource_link_tail == nullptr)
        {
            link->next = node->primary_resource_link_head;
            node->primary_resource_link_head = link;
            insert_runtime_tree_primary_resource_link(node, link);
        }
        else
        {
            link->next = node->primary_resource_link_tail->next;
            node->primary_resource_link_tail->next = link;
        }
        node->primary_resource_link_tail = link;
        if((node->flags & RUNTIME_TREE_RESIDENT) != 0)
            add_runtime_tree_auxiliary_name(node, link->file_name);
        return 0;
    }

    RuntimeNamedNode *named = script_runtime_root->runtime_nodes;
    while(named != nullptr && named->name != list_name)
        named = named->next;
    if(named != nullptr)
    {
        int32_t x = link->x;
        const int32_t y = link->y;
        auto *child = named->cache_entry_cursor;
        for(uint32_t index = 0; index < named->visible_entry_count; ++index)
        {
            const std::string generated_name = append_three_digit_decimal_suffix(link->identifier, index);
            void *resource_object = nullptr;
            void *primary_identity;
            uint32_t resource_value = 0;
            if(child == nullptr)
            {
                primary_identity = create_or_update_runtime_tree_primary_resource_link(node, generated_name, std::nullopt, (int32_t)link->source_value, x, y, link->image_flags);
                if(primary_identity != nullptr)
                    ((RuntimeTreePrimaryResourceLink *)primary_identity)->flags |= RUNTIME_PRIMARY_RESOURCE_REFRESH_PENDING;
            }
            else
            {
                resource_object = child->data;
                auto *expanded_resource = (RuntimeExpandedListResource *)resource_object;
                resource_value = expanded_resource->link_value;
                const auto *resource_name_end = std::find(std::begin(expanded_resource->primary_resource_name), std::end(expanded_resource->primary_resource_name), '\0');
                const std::string_view resource_name(expanded_resource->primary_resource_name, resource_name_end);
                primary_identity = create_or_update_runtime_tree_primary_resource_link(node, generated_name, resource_name, (int32_t)link->source_value, x, y, link->image_flags);
            }
            create_or_update_runtime_tree_link_0084(node, generated_name, x, y, x + named->zone_left, y + named->zone_top, 0, resource_object, primary_identity, (uintptr_t)named, resource_value,
                named->zone_bottom);
            if(child != nullptr)
            {
                child = child->next;
                if(child == named->cache_entry_cursor)
                    child = nullptr;
            }
            x += named->zone_right + named->zone_left;
        }
    }
    remove_owned_object(script_runtime_root->ownership.primary_resource_links, link);

    return 0;
}


RuntimeTreeNode *get_runtime_tree_root()
{
    return script_runtime_root != nullptr ? script_runtime_root->runtime_tree : nullptr;
}


RuntimeTreeNode *find_runtime_tree_tail()
{
    if(script_runtime_root == nullptr)
        return nullptr;
    RuntimeTreeNode *node = script_runtime_root->runtime_tree;
    if(node == nullptr)
        return nullptr;
    while(node->next != nullptr)
        node = node->next;

    return node;
}


RuntimeTreeNode *find_runtime_tree_ancestor_root(void *identity)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    RuntimeTreeNode *node = find_runtime_tree_node(script_runtime_root->runtime_tree, identity);
    if(node == nullptr)
        return nullptr;
    while(node->parent != nullptr && node->parent != (RuntimeTreeNode *)-1)
        node = node->parent;

    return node;
}


RuntimeTreeSceneLink *find_global_runtime_tree_scene_link_by_name(std::string_view name)
{
    for(RuntimeTreeSceneLink *link = script_runtime_root->global_scene_links; link != nullptr; link = link->next)
        if(link->name == name)
            return link;

    return nullptr;
}


RuntimeTreeSceneLink *find_runtime_tree_scene_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreeSceneLink *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        RuntimeTreeSceneLink *link = (RuntimeTreeSceneLink *)find_last_runtime_tree_scene_link(previous);
        if(link != nullptr)
            return link;
    }

    return parent->scene_link_tail;
}


void insert_runtime_tree_scene_link(RuntimeTreeNode *node, RuntimeTreeSceneLink *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->global_scene_link_tail != nullptr)
                script_runtime_root->global_scene_link_tail->next = link;
            else
                script_runtime_root->global_scene_links = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->global_scene_link_tail != nullptr)
            {
                link->next = script_runtime_root->global_scene_link_tail->next;
                script_runtime_root->global_scene_link_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_scene_links;
                script_runtime_root->global_scene_links = link;
            }
            return;
        }
        RuntimeTreeSceneLink *previous = find_runtime_tree_scene_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->scene_link_head;
        parent->scene_link_head = link;
        node = parent;
    }
}


void remove_runtime_tree_scene_link_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->scene_link_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreeSceneLink *successor = node->scene_link_tail->next;
            if(script_runtime_root->global_scene_link_tail != nullptr)
                script_runtime_root->global_scene_link_tail->next = successor;
            else
                script_runtime_root->global_scene_links = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            RuntimeTreeSceneLink *previous = script_runtime_root->global_scene_links;
            if(previous == node->scene_link_head)
            {
                if(script_runtime_root->global_scene_link_tail == node->scene_link_tail)
                    script_runtime_root->global_scene_link_tail = nullptr;
                script_runtime_root->global_scene_links = node->scene_link_tail->next;
                return;
            }
            while(previous->next != node->scene_link_head)
                previous = previous->next;
            if(script_runtime_root->global_scene_link_tail == node->scene_link_tail)
                script_runtime_root->global_scene_link_tail = previous;
            previous->next = node->scene_link_tail->next;
            return;
        }
        if(parent->scene_link_head != node->scene_link_head)
        {
            RuntimeTreeSceneLink *previous = parent->scene_link_head;
            while(previous->next != node->scene_link_head)
                previous = previous->next;
            previous->next = node->scene_link_tail->next;
            return;
        }
        if(find_last_runtime_tree_scene_link(parent) == node->scene_link_tail)
            parent->scene_link_head = nullptr;
        else
            parent->scene_link_head = node->scene_link_tail->next;
        parent = parent->parent;
        if(node->scene_link_tail == nullptr)
            return;
    }
}


RuntimeTreeSecondaryResourceLink *find_global_runtime_tree_secondary_resource_link_by_name(std::string_view name)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    for(RuntimeTreeSecondaryResourceLink *link = script_runtime_root->global_secondary_resource_links; link != nullptr; link = link->next)
        if(link->name == name)
            return link;

    return nullptr;
}


RuntimeTreeSecondaryResourceLink *find_runtime_tree_secondary_resource_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreeSecondaryResourceLink *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        RuntimeTreeSecondaryResourceLink *link = (RuntimeTreeSecondaryResourceLink *)find_last_runtime_tree_secondary_resource_link(previous);
        if(link != nullptr)
            return link;
    }

    return parent->secondary_resource_link_tail;
}


void insert_runtime_tree_secondary_resource_link(RuntimeTreeNode *node, RuntimeTreeSecondaryResourceLink *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->global_secondary_resource_link_tail != nullptr)
                script_runtime_root->global_secondary_resource_link_tail->next = link;
            else
                script_runtime_root->global_secondary_resource_links = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->global_secondary_resource_link_tail != nullptr)
            {
                link->next = script_runtime_root->global_secondary_resource_link_tail->next;
                script_runtime_root->global_secondary_resource_link_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_secondary_resource_links;
                script_runtime_root->global_secondary_resource_links = link;
            }
            return;
        }
        RuntimeTreeSecondaryResourceLink *previous = find_runtime_tree_secondary_resource_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->secondary_resource_link_head;
        parent->secondary_resource_link_head = link;
        node = parent;
    }
}


void remove_runtime_tree_secondary_resource_link_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->secondary_resource_link_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreeSecondaryResourceLink *successor = node->secondary_resource_link_tail->next;
            if(script_runtime_root->global_secondary_resource_link_tail != nullptr)
                script_runtime_root->global_secondary_resource_link_tail->next = successor;
            else
                script_runtime_root->global_secondary_resource_links = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            RuntimeTreeSecondaryResourceLink *previous = script_runtime_root->global_secondary_resource_links;
            if(previous == node->secondary_resource_link_head)
            {
                if(script_runtime_root->global_secondary_resource_link_tail == node->secondary_resource_link_tail)
                    script_runtime_root->global_secondary_resource_link_tail = nullptr;
                script_runtime_root->global_secondary_resource_links = node->secondary_resource_link_tail->next;
                return;
            }
            while(previous->next != node->secondary_resource_link_head)
                previous = previous->next;
            if(script_runtime_root->global_secondary_resource_link_tail == node->secondary_resource_link_tail)
                script_runtime_root->global_secondary_resource_link_tail = previous;
            previous->next = node->secondary_resource_link_tail->next;
            return;
        }
        if(parent->secondary_resource_link_head != node->secondary_resource_link_head)
        {
            RuntimeTreeSecondaryResourceLink *previous = parent->secondary_resource_link_head;
            while(previous->next != node->secondary_resource_link_head)
                previous = previous->next;
            previous->next = node->secondary_resource_link_tail->next;
            return;
        }
        if(find_last_runtime_tree_secondary_resource_link(parent) == node->secondary_resource_link_tail)
            parent->secondary_resource_link_head = nullptr;
        else
            parent->secondary_resource_link_head = node->secondary_resource_link_tail->next;
        parent = parent->parent;
        if(node->secondary_resource_link_tail == nullptr)
            return;
    }
}


RuntimeTreePrimaryResourceLink *find_runtime_tree_primary_resource_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreePrimaryResourceLink *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        auto *link = (RuntimeTreePrimaryResourceLink *)find_last_runtime_tree_primary_resource_link(previous);
        if(link != nullptr)
            return link;
    }

    return parent->primary_resource_link_tail;
}


void insert_runtime_tree_primary_resource_link(RuntimeTreeNode *node, RuntimeTreePrimaryResourceLink *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->plan_terminal != nullptr)
                script_runtime_root->global_primary_resource_link_tail->next = link;
            else
                script_runtime_root->global_primary_resource_links = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->plan_terminal != nullptr)
            {
                link->next = script_runtime_root->global_primary_resource_link_tail->next;
                script_runtime_root->global_primary_resource_link_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_primary_resource_links;
                script_runtime_root->global_primary_resource_links = link;
            }
            return;
        }
        RuntimeTreePrimaryResourceLink *previous = find_runtime_tree_primary_resource_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->primary_resource_link_head;
        parent->primary_resource_link_head = link;
        node = parent;
    }
}


void remove_runtime_tree_primary_resource_link_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->primary_resource_link_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreePrimaryResourceLink *successor = node->primary_resource_link_tail->next;
            if(script_runtime_root->plan_terminal != nullptr)
                script_runtime_root->global_primary_resource_link_tail->next = successor;
            else
                script_runtime_root->global_primary_resource_links = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            auto *previous = script_runtime_root->global_primary_resource_links;
            if(previous == node->primary_resource_link_head)
            {
                if(script_runtime_root->global_primary_resource_link_tail == node->primary_resource_link_tail)
                    script_runtime_root->plan_terminal = nullptr;
                script_runtime_root->global_primary_resource_links = node->primary_resource_link_tail->next;
                return;
            }
            while(previous->next != node->primary_resource_link_head)
                previous = previous->next;
            if(script_runtime_root->global_primary_resource_link_tail == node->primary_resource_link_tail)
                script_runtime_root->global_primary_resource_link_tail = previous;
            previous->next = node->primary_resource_link_tail->next;
            return;
        }
        if(parent->primary_resource_link_head != node->primary_resource_link_head)
        {
            RuntimeTreePrimaryResourceLink *previous = parent->primary_resource_link_head;
            while(previous->next != node->primary_resource_link_head)
                previous = previous->next;
            previous->next = node->primary_resource_link_tail->next;
            return;
        }
        if(find_last_runtime_tree_primary_resource_link(parent) == node->primary_resource_link_tail)
            parent->primary_resource_link_head = nullptr;
        else
            parent->primary_resource_link_head = node->primary_resource_link_tail->next;
        parent = parent->parent;
        if(node->primary_resource_link_tail == nullptr)
            return;
    }
}


void update_runtime_tree_primary_resource_link(void *tree_identity, void *link_identity, std::optional<std::string_view> name, int32_t x_delta, int32_t y_delta, uint32_t image_flags)
{
    RuntimeTreeNode *node = find_runtime_tree_node(script_runtime_root->runtime_tree, tree_identity);
    if(node == nullptr)
        return;
    RuntimeTreePrimaryResourceLink *link = node->primary_resource_link_head;
    while(link != nullptr && link->identity != link_identity)
        link = link->next;
    if(link == nullptr)
        return;
    if(name && link->file_name != *name)
    {
        link->file_name = *name;
        link->previous_resource_identity = link->resource_identity;
        link->resource_identity = nullptr;
    }
    if(x_delta != 0)
    {
        link->previous_x = link->x;
        link->x += x_delta;
    }
    if(y_delta != 0)
    {
        link->previous_y = link->y;
        link->y += y_delta;
    }
    if(image_flags != 0)
        link->image_flags = image_flags;
}


std::string append_three_digit_decimal_suffix(std::string_view prefix, uint32_t value)
{
    std::string output(prefix);
    for(uint32_t divisor = 100; divisor != 0; divisor /= 10)
    {
        uint32_t digit = value / divisor;
        output += (char)(digit + '0');
        value -= divisor * digit;
    }

    return output;
}


uint32_t parse_runtime_tree_link_0084(ScriptParserState *parser)
{
    auto value = parse_script_value_token(parser);
    if(!value)
        return 0;
    auto *link = add_owned_object(script_runtime_root->ownership.links_0084);
    RuntimeTreeNode *node = parser->owner;
    link->name = *value;
    link->identity = link;
    uint32_t code;
    do
    {
        code = parse_script_scope_code(parser);
        if(code == 0x00b00000)
        {
            const int32_t parameter = parse_script_integer_expression(parser);
            if(parameter != SCRIPT_INTEGER_INVALID)
                link->parameter = parameter;
            code = (uint32_t)parameter;
        }
        else if(code == 0x00800000)
        {
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
                link->primary_resource = find_global_runtime_tree_primary_resource_link_by_name(*value);
        }
        else if(code == 0x0b000000 || code == 0x02000000)
        {
            const bool position = code == 0x0b000000;
            const int32_t x = parse_script_integer_expression(parser);
            if(x != SCRIPT_INTEGER_INVALID)
                link->x = x;
            const int32_t y = parse_script_integer_expression(parser);
            if(y != SCRIPT_INTEGER_INVALID)
                link->y = y;
            const int32_t width = parse_script_integer_expression(parser);
            if(width != SCRIPT_INTEGER_INVALID)
                link->width = position ? width + link->x : width;
            const int32_t height = parse_script_integer_expression(parser);
            if(height != SCRIPT_INTEGER_INVALID)
                link->height = position ? height + link->y : height;
            code = (uint32_t)height;
        }
        else if(code == 0x0d000000)
        {
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
            {
                for(RuntimeVisualObject *visual = script_runtime_root->visual_objects; visual != nullptr; visual = visual->next)
                {
                    if(visual->name == *value)
                    {
                        link->mouse_visual = (RuntimeVisualObject *)visual->identity;
                        break;
                    }
                }
            }
        }
        else if(code == 0x0c000000 || code == 0x10000000)
        {
            const uint32_t command_code = code;
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
            {
                for(uint32_t index = 0; index < script_runtime_root->command_definition_count; ++index)
                {
                    if(script_runtime_root->command_definitions[index].name == *value)
                    {
                        const uint32_t bit = 1u << (index & 31);
                        link->command_mask |= bit;
                        if(command_code == 0x10000000)
                            link->primary_command_bit = bit;
                        break;
                    }
                }
            }
        }
        else if(code == SCRIPT_SCOPE_CONTAINER_CONDITION)
        {
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value && !script_object_container_state_matches_by_name(*value))
            {
                remove_owned_object(script_runtime_root->ownership.links_0084, link);
                return 0;
            }
        }
        else if(code == 0x30000000)
        {
            if(value = parse_script_value_token(parser))
                link->owner_object = find_script_object_by_name(*value);
        }
    } while(code != SCRIPT_PARSE_END);

    if(node->link_0084_tail == nullptr)
    {
        link->next = node->link_0084_head;
        node->link_0084_head = link;
        insert_runtime_tree_link_0084(node, link);
    }
    else
    {
        link->next = node->link_0084_tail->next;
        node->link_0084_tail->next = link;
    }
    node->link_0084_tail = link;

    return 0;
}


void *create_or_update_runtime_tree_primary_resource_link(void *tree_identity, std::string_view identifier, std::optional<std::string_view> file_name, int32_t source_value, int32_t x_delta,
    int32_t y_delta, uint32_t image_flags)
{
    RuntimeTreeNode *node = find_runtime_tree_node(script_runtime_root->runtime_tree, tree_identity);
    if(node == nullptr)
        return nullptr;
    RuntimeTreePrimaryResourceLink *link = node->primary_resource_link_head;
    while(link != nullptr && link->identifier != identifier)
        link = link->next;
    if(link == nullptr)
    {
        link = add_owned_object(script_runtime_root->ownership.primary_resource_links);
        link->identifier = identifier;
        link->identity = link;
        if(node->primary_resource_link_tail == nullptr)
        {
            link->next = node->primary_resource_link_head;
            node->primary_resource_link_head = link;
            insert_runtime_tree_primary_resource_link(node, link);
        }
        else
        {
            link->next = node->primary_resource_link_tail->next;
            node->primary_resource_link_tail->next = link;
        }
        node->primary_resource_link_tail = link;
    }
    if(file_name && link->file_name != *file_name)
    {
        link->file_name = *file_name;
        link->previous_resource_identity = link->resource_identity;
        link->resource_identity = nullptr;
    }
    if(x_delta != SCRIPT_INTEGER_INVALID)
    {
        link->previous_x = link->x;
        link->x += x_delta;
    }
    if(y_delta != SCRIPT_INTEGER_INVALID)
    {
        link->previous_y = link->y;
        link->y += y_delta;
    }
    if(source_value != SCRIPT_INTEGER_INVALID)
        link->source_value = (uint32_t)source_value;
    if(image_flags != 0)
        link->image_flags = image_flags;

    return link->identity;
}


void *create_or_update_runtime_tree_link_0084(void *tree_identity, std::string_view name, int32_t x, int32_t y, uint32_t width, uint32_t height, uintptr_t mouse_visual_value, void *owner_identity,
    void *primary_resource_identity, uintptr_t owner_group_identity, uint32_t command_mask, uint32_t parameter)
{
    RuntimeTreeNode *node = find_runtime_tree_node(script_runtime_root->runtime_tree, tree_identity);
    if(node == nullptr)
        return nullptr;
    bool existing = false;
    RuntimeTreeLink84 *link = node->link_0084_head;
    while(link != nullptr && link->name != name)
        link = link->next;
    if(link == nullptr)
    {
        link = add_owned_object(script_runtime_root->ownership.links_0084);
        link->name = name;
        link->owner_group_identity = owner_group_identity;
        link->identity = link;
        if(node->link_0084_tail == nullptr)
        {
            link->next = node->link_0084_head;
            node->link_0084_head = link;
            insert_runtime_tree_link_0084(node, link);
        }
        else
        {
            link->next = node->link_0084_tail->next;
            node->link_0084_tail->next = link;
        }
        node->link_0084_tail = link;
    }
    else
    {
        existing = true;
    }
    link->movement_deadline = RUNTIME_MOVEMENT_DEADLINE_INACTIVE;
    if(parameter != SCRIPT_INTEGER_INVALID)
        link->parameter = parameter;
    if(command_mask != 0)
        link->command_mask = command_mask;
    if(mouse_visual_value != 0)
        link->mouse_visual_value = mouse_visual_value;
    if(owner_identity != nullptr && owner_identity != link->owner_identity)
    {
        link->previous_owner_identity = link->owner_identity;
        link->owner_identity = owner_identity;
    }
    if(primary_resource_identity != nullptr && primary_resource_identity != link->primary_resource_identity)
    {
        link->previous_primary_resource_identity = link->primary_resource_identity;
        link->primary_resource_identity = primary_resource_identity;
    }
    if(x != 0 || y != 0 || width != 0 || height != 0)
    {
        if(existing && link->primary_resource_identity != nullptr)
            update_runtime_tree_primary_resource_link(tree_identity, link->primary_resource_identity, std::nullopt, x - link->x, y - link->y, 0);
        link->x = x;
        link->y = y;
        link->width = width;
        link->height = height;
    }

    return link->identity;
}


RuntimeTreePrimaryResourceLink *find_global_runtime_tree_primary_resource_link_by_name(std::string_view name)
{
    auto *link = script_runtime_root->global_primary_resource_links;
    while(link != nullptr)
    {
        if(link->identifier == name)
            return link;
        link = link->next;
    }

    return nullptr;
}


RuntimeTreeLink84 *find_last_runtime_tree_link_0084(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            RuntimeTreeLink84 *result = find_last_runtime_tree_link_0084(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->link_0084_tail;
}


RuntimeTreeLink84 *find_runtime_tree_link_0084_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreeLink84 *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        RuntimeTreeLink84 *link = find_last_runtime_tree_link_0084(previous);
        if(link != nullptr)
            return link;
    }

    return parent->link_0084_tail;
}


void insert_runtime_tree_link_0084(RuntimeTreeNode *node, RuntimeTreeLink84 *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->global_link_0084_tail != nullptr)
                script_runtime_root->global_link_0084_tail->next = link;
            else
                script_runtime_root->global_link_0084_head = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->global_link_0084_tail != nullptr)
            {
                link->next = script_runtime_root->global_link_0084_tail->next;
                script_runtime_root->global_link_0084_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_link_0084_head;
                script_runtime_root->global_link_0084_head = link;
            }
            return;
        }
        RuntimeTreeLink84 *previous = find_runtime_tree_link_0084_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->link_0084_head;
        parent->link_0084_head = link;
        node = parent;
    }
}


void remove_runtime_tree_link_0084_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->link_0084_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreeLink84 *successor = node->link_0084_tail->next;
            if(script_runtime_root->global_link_0084_tail != nullptr)
                script_runtime_root->global_link_0084_tail->next = successor;
            else
                script_runtime_root->global_link_0084_head = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            RuntimeTreeLink84 *previous = script_runtime_root->global_link_0084_head;
            if(previous == node->link_0084_head)
            {
                if(script_runtime_root->global_link_0084_tail == node->link_0084_tail)
                    script_runtime_root->global_link_0084_tail = nullptr;
                script_runtime_root->global_link_0084_head = node->link_0084_tail->next;
                return;
            }
            while(previous->next != node->link_0084_head)
                previous = previous->next;
            if(script_runtime_root->global_link_0084_tail == node->link_0084_tail)
                script_runtime_root->global_link_0084_tail = previous;
            previous->next = node->link_0084_tail->next;
            return;
        }
        if(parent->link_0084_head != node->link_0084_head)
        {
            RuntimeTreeLink84 *previous = parent->link_0084_head;
            while(previous->next != node->link_0084_head)
                previous = previous->next;
            previous->next = node->link_0084_tail->next;
            return;
        }
        if(find_last_runtime_tree_link_0084(parent) == node->link_0084_tail)
            parent->link_0084_head = nullptr;
        else
            parent->link_0084_head = node->link_0084_tail->next;
        parent = parent->parent;
        if(node->link_0084_tail == nullptr)
            return;
    }
}


void update_runtime_tree_link_0084(void *tree_identity, void *link_identity, int32_t x, int32_t y, uint32_t width, uint32_t height, uintptr_t mouse_visual_value, void *owner_identity,
    void *primary_resource_identity, uintptr_t owner_group_identity, uint32_t command_mask, uint32_t parameter)
{
    RuntimeTreeNode *node = find_runtime_tree_node(script_runtime_root->runtime_tree, tree_identity);
    if(node == nullptr)
        return;
    RuntimeTreeLink84 *link = node->link_0084_head;
    while(link != nullptr && link->identity != link_identity)
        link = link->next;
    if(link == nullptr)
        return;
    if(parameter != SCRIPT_INTEGER_INVALID)
        link->parameter = parameter;
    if(command_mask != 0)
        link->command_mask = command_mask;
    if(mouse_visual_value != 0)
        link->mouse_visual_value = mouse_visual_value;
    if(owner_identity != nullptr && owner_identity != link->owner_identity)
    {
        link->previous_owner_identity = link->owner_identity;
        link->owner_identity = owner_identity;
    }
    if(primary_resource_identity != nullptr && primary_resource_identity != link->primary_resource_identity)
    {
        link->previous_primary_resource_identity = link->primary_resource_identity;
        link->primary_resource_identity = primary_resource_identity;
    }
    if(owner_group_identity != 0)
        link->owner_group_identity = owner_group_identity;
    if(x != 0 || y != 0 || width != 0 || height != 0)
    {
        if(link->primary_resource_identity != nullptr)
            update_runtime_tree_primary_resource_link(tree_identity, link->primary_resource_identity, std::nullopt, x - link->x, y - link->y, 0);
        link->x = x;
        link->y = y;
        link->width = width;
        link->height = height;
    }
}


RuntimeTreeLink84 *find_global_runtime_tree_link_0084_by_name(std::string_view name)
{
    for(RuntimeTreeLink84 *link = script_runtime_root->global_link_0084_head; link != nullptr; link = link->next)
        if(link->name == name)
            return link;

    return nullptr;
}


RuntimeTreeLink84 *find_global_runtime_tree_link_0084_by_identity(void *identity)
{
    for(RuntimeTreeLink84 *link = script_runtime_root->global_link_0084_head; link != nullptr; link = link->next)
        if(link->identity == identity)
            return link;

    return nullptr;
}


uint32_t parse_runtime_tree_link_008c(ScriptParserState *parser)
{
    auto value = parse_script_value_token(parser);
    if(!value)
        return 0;
    auto *link = add_owned_object(script_runtime_root->ownership.links_008c);
    RuntimeTreeNode *node = parser->owner;
    link->name = std::move(*value);
    link->identity = link;
    uint32_t code;
    do
    {
        code = parse_script_scope_code(parser);
        if(code == 0x00500000)
        {
            const int32_t first = parse_script_integer_expression(parser);
            if(first != SCRIPT_INTEGER_INVALID)
                link->line_first = first;
            const int32_t second = parse_script_integer_expression(parser);
            if(second != SCRIPT_INTEGER_INVALID)
                link->line_second = second;
            link->flags |= RUNTIME_PATH_HAS_LINE_DELTA;
            code = (uint32_t)second;
        }
        else if(code == 0x00400000)
        {
            link->flags |= RUNTIME_PATH_HAS_RADIUS;
        }
        else if(code == 0x00600000)
        {
            const int32_t time = parse_script_integer_expression(parser);
            if(time != SCRIPT_INTEGER_INVALID)
                link->time = time;
            code = (uint32_t)time;
        }
        else if(code == 0x02000000)
        {
            const int32_t x = parse_script_integer_expression(parser);
            if(x != SCRIPT_INTEGER_INVALID)
                link->x = x;
            const int32_t y = parse_script_integer_expression(parser);
            if(y != SCRIPT_INTEGER_INVALID)
                link->y = y;
            const int32_t width = parse_script_integer_expression(parser);
            if(width != SCRIPT_INTEGER_INVALID)
                link->width = width;
            const int32_t height = parse_script_integer_expression(parser);
            if(height != SCRIPT_INTEGER_INVALID)
                link->height = height;
            code = (uint32_t)height;
        }
    } while(code != SCRIPT_PARSE_END);

    if(node->link_008c_tail == nullptr)
    {
        link->next = node->link_008c_head;
        node->link_008c_head = link;
        insert_runtime_tree_link_008c(node, link);
    }
    else
    {
        link->next = node->link_008c_tail->next;
        node->link_008c_tail->next = link;
    }
    node->link_008c_tail = link;

    return 0;
}


uint32_t parse_runtime_tree_link_007c(ScriptParserState *parser)
{
    auto value = parse_script_value_token(parser);
    if(!value)
        return 0;
    auto *link = add_owned_object(script_runtime_root->ownership.links_007c);
    RuntimeTreeNode *node = parser->owner;
    link->name = std::move(*value);
    link->identity = link;
    link->parser = *parser;
    link->parser.start_offset = parser->cursor;
    link->parser.cursor = parser->cursor;
    if((node->flags & RUNTIME_TREE_SECTION_FALLBACK_ENABLED) != 0)
        link->owner_flags |= RUNTIME_SCRIPT_LINK_TREE_FALLBACK;

    uint32_t code;
    do
    {
        code = parse_script_scope_code(parser);
        if(code == SCRIPT_SCOPE_UP_DOWN)
        {
            link->flags |= RUNTIME_INTERACTION_UP_DOWN;
        }
        else if(code == SCRIPT_SCOPE_NO_MATCHES)
        {
            link->flags |= RUNTIME_INTERACTION_NO_MATCHES;
        }
        else if(code == SCRIPT_SCOPE_RANDOM)
        {
            const int32_t minimum = parse_script_integer_expression(parser);
            if(minimum != SCRIPT_INTEGER_INVALID)
                link->random_minimum = minimum;
            const int32_t maximum = parse_script_integer_expression(parser);
            if(maximum != SCRIPT_INTEGER_INVALID)
                link->random_maximum = maximum;
            link->flags |= RUNTIME_INTERACTION_RANDOM_RANGE;
            code = (uint32_t)maximum;
        }
        else if(code == SCRIPT_SCOPE_IMAGE)
        {
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
            {
                link->primary_resource = find_global_runtime_tree_primary_resource_link_by_name(*value);
                if(link->primary_resource != nullptr)
                    link->flags |= RUNTIME_INTERACTION_PRIMARY_RESOURCE;
            }
        }
        else if(code == SCRIPT_SCOPE_TRANSPARENT)
        {
            link->flags |= RUNTIME_INTERACTION_TRANSPARENT;
        }
        else if(code == SCRIPT_SCOPE_KEY_UP)
        {
            link->flags |= RUNTIME_INTERACTION_PARENT_COMMAND;
        }
        else if(code == SCRIPT_SCOPE_SOURCE || code == SCRIPT_SCOPE_DESTINATION)
        {
            const bool source = code == SCRIPT_SCOPE_SOURCE;
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
            {
                for(ScriptObjectState *object = script_runtime_root->objects; object != nullptr; object = object->next)
                {
                    if(object->name == *value)
                    {
                        if(source)
                        {
                            link->source_object = object;
                            link->flags |= RUNTIME_INTERACTION_SOURCE;
                        }
                        else
                        {
                            link->destination_object = object;
                            link->flags |= RUNTIME_INTERACTION_DESTINATION;
                        }
                        break;
                    }
                }
            }
        }
        else if(code == SCRIPT_SCOPE_RECTANGLE)
        {
            const int32_t x = parse_script_integer_expression(parser);
            if(x != SCRIPT_INTEGER_INVALID)
                link->x = x;
            const int32_t y = parse_script_integer_expression(parser);
            if(y != SCRIPT_INTEGER_INVALID)
                link->y = y;
            const int32_t width = parse_script_integer_expression(parser);
            if(width != SCRIPT_INTEGER_INVALID)
                link->width = width;
            const int32_t height = parse_script_integer_expression(parser);
            if(height != SCRIPT_INTEGER_INVALID)
                link->height = height;
            link->flags |= RUNTIME_INTERACTION_RECTANGLE;
            code = (uint32_t)height;
        }
        else if(code == SCRIPT_SCOPE_COMMAND)
        {
            value = parse_script_value_token(parser);
            code = value ? 0 : SCRIPT_PARSE_END;
            if(value)
            {
                for(uint32_t index = 0; index < script_runtime_root->command_definition_count; ++index)
                {
                    if(script_runtime_root->command_definitions[index].name == *value)
                    {
                        link->command_bit = 1u << (index & 31);
                        link->flags |= RUNTIME_INTERACTION_COMMAND;
                        break;
                    }
                }
            }
        }
        else if(code == SCRIPT_SCOPE_CONTAINER_CONDITION)
        {
            value = parse_script_value_token(parser);
            if(value)
            {
                link->condition = find_script_condition_container_by_name(*value);
                if(link->condition != nullptr)
                    link->flags |= RUNTIME_INTERACTION_CONDITION;
            }
        }
        else if(code == SCRIPT_SCOPE_ZONE)
        {
            value = parse_script_value_token(parser);
            if(value)
            {
                link->zone_link = find_global_runtime_tree_link_0084_by_name(*value);
                if(link->zone_link != nullptr)
                    link->flags |= RUNTIME_INTERACTION_ZONE;
            }
        }
    } while(code != SCRIPT_PARSE_END);

    if(node->link_007c_tail == nullptr)
    {
        link->next = node->link_007c_head;
        node->link_007c_head = link;
        insert_runtime_tree_link_007c(node, link);
    }
    else
    {
        link->next = node->link_007c_tail->next;
        node->link_007c_tail->next = link;
    }
    node->link_007c_tail = link;

    return 0;
}


RuntimeTreeInteractionCriteria make_runtime_tree_interaction_criteria(const RuntimeTreeLink7C *link)
{
    return { link->command_bit, link->source_object, link->destination_object, link->zone_link, link->reserved_0084, link->x, link->y, link->width, link->height, link->primary_resource,
        link->condition, link->random_minimum, link->random_maximum, link->reserved_00a8, link->flags, link->reserved_00b0, link };
}


uint32_t match_runtime_tree_link_007c_interaction_internal(uintptr_t *state, const RuntimeTreeInteractionCriteria *criteria, const RuntimeTreeLink7C *criteria_link)
{
    uint32_t criteria_flags = criteria->flags;
    if(criteria_flags == 0)
        return 1;
    const uint32_t state_flags = (uint32_t)state[14];
    if((criteria_flags & RUNTIME_INTERACTION_UP_DOWN) != 0)
        criteria_flags |= state_flags & RUNTIME_INTERACTION_PARENT_COMMAND;
    if((criteria_flags & RUNTIME_INTERACTION_VALUE_MASK) != 0)
    {
        if((criteria_flags & state_flags) != (criteria_flags & RUNTIME_INTERACTION_STATE_MASK))
            return 0;
        if(((criteria_flags ^ state_flags) & RUNTIME_INTERACTION_HIGH_STATE_MASK) != 0)
            return 0;
    }
    for(uint32_t index = 0; index < 5; ++index)
    {
        const uintptr_t values[]{ criteria->command_bit, (uintptr_t)criteria->source_object, (uintptr_t)criteria->destination_object, (uintptr_t)criteria->zone_link, criteria->reserved_0084 };
        if((criteria_flags & (1u << index)) != 0 && values[index] != state[index])
            return 0;
    }
    if((criteria_flags & RUNTIME_INTERACTION_RANDOM_RANGE) != 0)
    {
        const int32_t value = select_bounded_random_value(-10000, 10000);
        if(value < criteria->random_minimum || value > criteria->random_maximum)
            return 0;
    }
    if((criteria_flags & RUNTIME_INTERACTION_CONDITION) != 0 && !script_object_container_state_matches_by_identity(criteria->condition))
        return 0;
    if((criteria_flags & RUNTIME_INTERACTION_PRIMARY_RESOURCE) != 0)
    {
        RuntimeTreePrimaryResourceLink *primary = criteria->primary_resource;
        if(primary == nullptr)
            return 0;
        if((criteria_flags & RUNTIME_INTERACTION_RECTANGLE) != 0)
        {
            if((int32_t)criteria->width < primary->x || (int32_t)criteria->height < primary->y || primary->x + (int32_t)primary->width < criteria->x
                || primary->y + (int32_t)primary->height < criteria->y)
            {
                return 0;
            }
        }
    }
    if((criteria_flags & RUNTIME_INTERACTION_NO_MATCHES) != 0)
    {
        for(RuntimeTreeLink7C *candidate = script_runtime_root->global_link_007c_head; candidate != nullptr; candidate = candidate->next)
        {
            if(candidate != criteria_link && ((candidate->flags ^ state_flags) & RUNTIME_INTERACTION_CANDIDATE_MASK) == 0)
            {
                const RuntimeTreeInteractionCriteria candidate_criteria = make_runtime_tree_interaction_criteria(candidate);
                uintptr_t state_copy[16];
                std::memcpy(state_copy, state, sizeof(state_copy));
                if(match_runtime_tree_link_007c_interaction_internal(state_copy, &candidate_criteria, candidate) != 0)
                    return 0;
            }
        }
        state[14] = criteria_flags;
    }
    const uint32_t retained_state_mask = ~(criteria_flags & ~RUNTIME_INTERACTION_PRESERVED_STATE_MASK);
    if((criteria_flags & RUNTIME_INTERACTION_TRANSPARENT) == 0)
        state[14] &= retained_state_mask;

    return 1;
}


void seek_runtime_tree_link_007c_label(void *identity, std::string_view label)
{
    RuntimeTreeLink7C *link = script_runtime_root->global_link_007c_head;
    while(link != nullptr && link->identity != identity)
        link = link->next;
    if(link == nullptr)
        return;
    const uint32_t saved_cursor = link->parser.cursor;
    link->parser.cursor = link->parser.start_offset;
    uint32_t opcode;
    do
    {
        opcode = parse_script_opcode(&link->parser);
        if(opcode == 0x000a0000)
        {
            const std::optional<std::string> value = parse_script_value_token(&link->parser);
            if(!value)
                break;
            if(*value == label)
                return;
        }
    } while(opcode != SCRIPT_PARSE_END);
    link->parser.cursor = saved_cursor;
}


uint32_t find_runtime_tree_link_007c_opcode_value(void *identity, uint32_t opcode, std::string_view value, int restore_cursor)
{
    RuntimeTreeLink7C *link = script_runtime_root->global_link_007c_head;
    while(link != nullptr && link->identity != identity)
        link = link->next;
    if(link == nullptr)
        return SCRIPT_PARSE_END;
    const uint32_t saved_cursor = link->parser.cursor;
    link->parser.cursor = link->parser.start_offset;
    uint32_t result;
    do
    {
        result = parse_script_opcode(&link->parser);
        if(result == opcode)
        {
            const std::optional<std::string> parsed_value = parse_script_value_token(&link->parser);
            if(!parsed_value)
                break;
            if(*parsed_value == value)
            {
                result = link->parser.cursor;
                if(restore_cursor == 0)
                    return result;
                break;
            }
        }
    } while(result != SCRIPT_PARSE_END);
    link->parser.cursor = saved_cursor;

    return result;
}


uint32_t scan_runtime_tree_link_007c_control_boundary(void *identity, uint32_t requested_boundary)
{
    RuntimeTreeLink7C *link = script_runtime_root->global_link_007c_head;
    while(link != nullptr && link->identity != identity)
        link = link->next;
    if(link == nullptr)
        return 0;
    int32_t nesting = 0;
    for(;;)
    {
        const uint32_t opcode = parse_script_opcode(&link->parser);
        if(opcode == 0x00006000)
        {
            if(nesting == 0)
                return opcode;
            --nesting;
        }
        else if(opcode == 0x00004000 || opcode == 0x00040000 || opcode == 0x00050000)
        {
            ++nesting;
        }
        else if(opcode == 0x00060000 && requested_boundary == 0x00060000 && nesting == 0)
        {
            return opcode;
        }
        if(opcode == SCRIPT_PARSE_END)
            return opcode;
    }
}


uint32_t activate_runtime_tree_link_007c(RuntimeTreeLink7C *link)
{
    ScriptRuntimeRoot *root = script_runtime_root;
    if(root == nullptr || link == nullptr || (link->owner_flags & RUNTIME_SCRIPT_LINK_ACTIVE) != 0)
        return root != nullptr && link != nullptr ? 1u : 0u;
    const uint32_t index = root->transient_index_1;
    const bool empty = root->transient_index_2 == index;
    if(empty)
        root->event_records[index][14] = 0;
    const RuntimeTreeInteractionCriteria criteria = make_runtime_tree_interaction_criteria(link);
    const uint32_t matched = match_runtime_tree_link_007c_interaction_internal(root->event_records[index], &criteria, link);
    if(matched != 0)
    {
        link->owner_flags |= RUNTIME_SCRIPT_LINK_ACTIVE;
        if(!empty && (link->flags & RUNTIME_INTERACTION_STATE_MASK) != 0 && (root->event_records[index][14] & RUNTIME_INTERACTION_STATE_MASK) == 0)
        {
            ++root->transient_index_1;
            if(root->transient_index_1 == 0x20)
                root->transient_index_1 = 0;
        }
        return 1;
    }

    return 0;
}


RuntimeTreeLink7C *find_last_runtime_tree_link_007c(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            RuntimeTreeLink7C *result = find_last_runtime_tree_link_007c(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->link_007c_tail;
}


RuntimeTreeLink7C *find_runtime_tree_link_007c_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreeLink7C *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        RuntimeTreeLink7C *link = find_last_runtime_tree_link_007c(previous);
        if(link != nullptr)
            return link;
    }

    return parent->link_007c_tail;
}


void insert_runtime_tree_link_007c(RuntimeTreeNode *node, RuntimeTreeLink7C *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->global_link_007c_tail != nullptr)
                script_runtime_root->global_link_007c_tail->next = link;
            else
                script_runtime_root->global_link_007c_head = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->global_link_007c_tail != nullptr)
            {
                link->next = script_runtime_root->global_link_007c_tail->next;
                script_runtime_root->global_link_007c_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_link_007c_head;
                script_runtime_root->global_link_007c_head = link;
            }
            return;
        }
        RuntimeTreeLink7C *previous = find_runtime_tree_link_007c_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->link_007c_head;
        parent->link_007c_head = link;
        node = parent;
    }
}


void remove_runtime_tree_link_007c_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->link_007c_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreeLink7C *successor = node->link_007c_tail->next;
            if(script_runtime_root->global_link_007c_tail != nullptr)
                script_runtime_root->global_link_007c_tail->next = successor;
            else
                script_runtime_root->global_link_007c_head = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            RuntimeTreeLink7C *previous = script_runtime_root->global_link_007c_head;
            if(previous == node->link_007c_head)
            {
                if(script_runtime_root->global_link_007c_tail == node->link_007c_tail)
                    script_runtime_root->global_link_007c_tail = nullptr;
                script_runtime_root->global_link_007c_head = node->link_007c_tail->next;
                return;
            }
            while(previous->next != node->link_007c_head)
                previous = previous->next;
            if(script_runtime_root->global_link_007c_tail == node->link_007c_tail)
                script_runtime_root->global_link_007c_tail = previous;
            previous->next = node->link_007c_tail->next;
            return;
        }
        if(parent->link_007c_head != node->link_007c_head)
        {
            RuntimeTreeLink7C *previous = parent->link_007c_head;
            while(previous->next != node->link_007c_head)
                previous = previous->next;
            previous->next = node->link_007c_tail->next;
            return;
        }
        if(find_last_runtime_tree_link_007c(parent) == node->link_007c_tail)
            parent->link_007c_head = nullptr;
        else
            parent->link_007c_head = node->link_007c_tail->next;
        parent = parent->parent;
        if(node->link_007c_tail == nullptr)
            return;
    }
}


ScriptObjectContainer *find_last_script_object_container(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            ScriptObjectContainer *result = find_last_script_object_container(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->container_tail;
}


ScriptObjectContainer *find_script_object_container_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (ScriptObjectContainer *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        ScriptObjectContainer *container = find_last_script_object_container(previous);
        if(container != nullptr)
            return container;
    }

    return parent->container_tail;
}


uint32_t parse_script_object_container(ScriptParserState *parser)
{
    auto container_name = parse_script_value_token(parser);
    if(!container_name)
        return 0;

    auto *container = add_owned_object(script_runtime_root->ownership.containers);

    RuntimeTreeNode *node = parser->owner;
    container->name = std::move(*container_name);
    container->identity = container;
    if(node->container_tail == nullptr)
    {
        container->next = node->container_head;
        node->container_head = container;
        insert_script_object_container(node, container);
    }
    else
    {
        container->next = node->container_tail->next;
        node->container_tail->next = container;
    }
    node->container_tail = container;

    uint32_t truth_value = 0;
    while(true)
    {
        const auto object_name = parse_script_value_token(parser);
        if(!object_name)
            return 0;
        const auto field_name = parse_script_value_token(parser);
        if(!field_name)
            return 0;
        ScriptValue value = parse_script_typed_value(parser);

        const auto *boolean_value = std::get_if<ScriptBooleanValue>(&value);
        const auto *integer_value = std::get_if<int32_t>(&value);
        const auto *string_value = std::get_if<std::string>(&value);
        const uint32_t parsed_value = boolean_value != nullptr                          ? (uint32_t)*boolean_value
                                    : integer_value != nullptr                          ? (uint32_t)*integer_value
                                    : string_value != nullptr && !string_value->empty() ? (uint8_t)string_value->front()
                                                                                        : 0;
        uint32_t next_truth_value = truth_value;
        if(*object_name != "GLOBAL_SYSTEM_STATE")
        {
            if(boolean_value != nullptr || integer_value != nullptr || string_value != nullptr)
                next_truth_value = parsed_value;

            ScriptObjectState *object = find_script_object_by_name(*object_name);
            if(object == nullptr)
            {
                object = create_script_object_state(*object_name);
                container->slots[container->slot_count].object = object;
            }
            ++container->slot_count;
            query_or_create_script_object_field(*object_name, *field_name, value);
            uint32_t field_mask = 0;
            for(uint32_t index = 0; index < object->field_count; ++index)
                if(object->field_names[index] == *field_name)
                    field_mask = 1u << (index & 31);
            if(field_mask == 0)
            {
                --container->slot_count;
            }
            else
            {
                if(next_truth_value != SCRIPT_BOOLEAN_FALSE && (int32_t)next_truth_value > 0)
                    container->required_mask |= 1u << ((container->slot_count - 1) & 31);
                ScriptObjectSlot &slot = container->slots[container->slot_count - 1];
                slot.active_field_mask = &object->active_field_mask;
                slot.field_mask = field_mask;
            }
        }
        else if(boolean_value != nullptr)
        {
            const auto append_system_slot = [&](uint32_t field_mask)
            {
                ++container->slot_count;
                if(parsed_value != SCRIPT_BOOLEAN_FALSE)
                    container->required_mask |= 1u << ((container->slot_count - 1) & 31);
                ScriptObjectSlot &slot = container->slots[container->slot_count - 1];
                slot.active_field_mask = &script_runtime_root->flags;
                slot.field_mask = field_mask;
            };
            if(*field_name == "DRIVE_BUSY")
                append_system_slot(0x10);
            if(*field_name == "NOCOMMENT")
                append_system_slot(1);
            if(*field_name == "INVENTORY_OPEN")
                append_system_slot(SCRIPT_RUNTIME_INVENTORY_OPEN);
            if(*field_name == "INVENTORY_CLOSE")
                append_system_slot(SCRIPT_RUNTIME_INVENTORY_CLOSE);
            next_truth_value = parsed_value;
        }
        truth_value = next_truth_value;
    }
}


void insert_script_object_container(RuntimeTreeNode *node, ScriptObjectContainer *container)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->container_tail != nullptr)
                script_runtime_root->container_tail->next = container;
            else
                script_runtime_root->containers = container;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->container_tail != nullptr)
            {
                container->next = script_runtime_root->container_tail->next;
                script_runtime_root->container_tail->next = container;
            }
            else
            {
                container->next = script_runtime_root->containers;
                script_runtime_root->containers = container;
            }
            return;
        }
        ScriptObjectContainer *previous = find_script_object_container_insertion_predecessor(node);
        if(previous != nullptr)
        {
            container->next = previous->next;
            previous->next = container;
            return;
        }
        container->next = parent->container_head;
        parent->container_head = container;
        node = parent;
    }
}


void remove_script_object_container_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->container_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            ScriptObjectContainer *successor = node->container_tail->next;
            if(script_runtime_root->container_tail != nullptr)
                script_runtime_root->container_tail->next = successor;
            else
                script_runtime_root->containers = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            ScriptObjectContainer *previous = script_runtime_root->containers;
            if(previous == node->container_head)
            {
                if(script_runtime_root->container_tail == node->container_tail)
                    script_runtime_root->container_tail = nullptr;
                script_runtime_root->containers = node->container_tail->next;
                return;
            }
            while(previous->next != node->container_head)
                previous = previous->next;
            if(script_runtime_root->container_tail == node->container_tail)
                script_runtime_root->container_tail = previous;
            previous->next = node->container_tail->next;
            return;
        }
        if(parent->container_head != node->container_head)
        {
            ScriptObjectContainer *previous = parent->container_head;
            while(previous->next != node->container_head)
                previous = previous->next;
            previous->next = node->container_tail->next;
            return;
        }
        if(find_last_script_object_container(parent) == node->container_tail)
            parent->container_head = nullptr;
        else
            parent->container_head = node->container_tail->next;
        parent = parent->parent;
        if(node->container_tail == nullptr)
            return;
    }
}


bool destroy_script_object_container(ScriptObjectContainer *container)
{
    bool result = true;
    for(uint32_t index = 0; index < container->slot_count; ++index)
        if(container->slots[index].object != nullptr)
            result &= remove_owned_object(script_runtime_root->ownership.script_objects, container->slots[index].object);

    return result & remove_owned_object(script_runtime_root->ownership.containers, container);
}

// Shared helper for the container-state queries.
static bool script_object_container_state_matches(ScriptObjectContainer *container)
{
    container->current_mask = 0;
    for(uint32_t index = 0; index < container->slot_count; ++index)
        if((*container->slots[index].active_field_mask & container->slots[index].field_mask) != 0)
            container->current_mask |= 1u << (index & 0x1f);

    return container->required_mask == container->current_mask;
}


bool script_object_container_state_matches_by_identity(void *identity)
{
    if(script_runtime_root == nullptr)
        return false;
    for(ScriptObjectContainer *container = script_runtime_root->containers; container != nullptr; container = container->next)
        if(container->identity == identity)
            return script_object_container_state_matches(container);

    return true;
}


bool script_object_container_state_matches_by_name(std::string_view name)
{
    if(script_runtime_root == nullptr)
        return false;
    for(ScriptObjectContainer *container = script_runtime_root->containers; container != nullptr; container = container->next)
        if(container->name == name)
            return script_object_container_state_matches(container);

    return true;
}


ScriptObjectContainer *find_script_condition_container_by_name(std::string_view name)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    for(ScriptObjectContainer *container = script_runtime_root->containers; container != nullptr; container = container->next)
        if(container->name == name)
            return container;

    return nullptr;
}


RuntimeTreeLink8C *find_last_runtime_tree_link_008c(RuntimeTreeNode *root)
{
    if(root == nullptr)
        return nullptr;
    RuntimeTreeNode *child = root->child;
    if(child != nullptr)
    {
        while(child->next != nullptr)
            child = child->next;
        while(child != nullptr)
        {
            RuntimeTreeLink8C *result = find_last_runtime_tree_link_008c(child);
            if(result != nullptr)
                return result;
            child = child->previous;
        }
    }

    return root->link_008c_tail;
}


RuntimeTreeLink8C *find_runtime_tree_link_008c_insertion_predecessor(RuntimeTreeNode *node)
{
    RuntimeTreeNode *parent = node->parent;
    if(parent == nullptr || parent == (RuntimeTreeNode *)-1)
        return (RuntimeTreeLink8C *)-1;
    for(RuntimeTreeNode *previous = node->previous; previous != nullptr; previous = previous->previous)
    {
        RuntimeTreeLink8C *link = find_last_runtime_tree_link_008c(previous);
        if(link != nullptr)
            return link;
    }

    return parent->link_008c_tail;
}


void insert_runtime_tree_link_008c(RuntimeTreeNode *node, RuntimeTreeLink8C *link)
{
    while(true)
    {
        RuntimeTreeNode *parent = node->parent;
        if(parent == nullptr)
        {
            if(script_runtime_root->global_link_008c_tail != nullptr)
                script_runtime_root->global_link_008c_tail->next = link;
            else
                script_runtime_root->global_link_008c_head = link;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            if(script_runtime_root->global_link_008c_tail != nullptr)
            {
                link->next = script_runtime_root->global_link_008c_tail->next;
                script_runtime_root->global_link_008c_tail->next = link;
            }
            else
            {
                link->next = script_runtime_root->global_link_008c_head;
                script_runtime_root->global_link_008c_head = link;
            }
            return;
        }
        RuntimeTreeLink8C *previous = find_runtime_tree_link_008c_insertion_predecessor(node);
        if(previous != nullptr)
        {
            link->next = previous->next;
            previous->next = link;
            return;
        }
        link->next = parent->link_008c_head;
        parent->link_008c_head = link;
        node = parent;
    }
}


void remove_runtime_tree_link_008c_range(RuntimeTreeNode *parent, RuntimeTreeNode *node)
{
    if(node->link_008c_tail == nullptr)
        return;
    while(true)
    {
        if(parent == nullptr)
        {
            RuntimeTreeLink8C *successor = node->link_008c_tail->next;
            if(script_runtime_root->global_link_008c_tail != nullptr)
                script_runtime_root->global_link_008c_tail->next = successor;
            else
                script_runtime_root->global_link_008c_head = successor;
            return;
        }
        if(parent == (RuntimeTreeNode *)-1)
        {
            RuntimeTreeLink8C *previous = script_runtime_root->global_link_008c_head;
            if(previous == node->link_008c_head)
            {
                if(script_runtime_root->global_link_008c_tail == node->link_008c_tail)
                    script_runtime_root->global_link_008c_tail = nullptr;
                script_runtime_root->global_link_008c_head = node->link_008c_tail->next;
                return;
            }
            while(previous->next != node->link_008c_head)
                previous = previous->next;
            if(script_runtime_root->global_link_008c_tail == node->link_008c_tail)
                script_runtime_root->global_link_008c_tail = previous;
            previous->next = node->link_008c_tail->next;
            return;
        }
        if(parent->link_008c_head != node->link_008c_head)
        {
            RuntimeTreeLink8C *previous = parent->link_008c_head;
            while(previous->next != node->link_008c_head)
                previous = previous->next;
            previous->next = node->link_008c_tail->next;
            return;
        }
        if(find_last_runtime_tree_link_008c(parent) == node->link_008c_tail)
            parent->link_008c_head = nullptr;
        else
            parent->link_008c_head = node->link_008c_tail->next;
        parent = parent->parent;
        if(node->link_008c_tail == nullptr)
            return;
    }
}


RuntimeTreeLink8C *find_global_runtime_tree_link_008c_by_name(std::string_view name)
{
    if(script_runtime_root == nullptr)
        return nullptr;
    for(RuntimeTreeLink8C *link = script_runtime_root->global_link_008c_head; link != nullptr; link = link->next)
        if(link->name == name)
            return link;

    return nullptr;
}

}
