#include <array>
#include <cstdint>
#include <iostream>
#include "display_types.h"
#include "media_types.h"
#include "runtime_services.h"
#include "runtime_tree_types.h"
#include "script_types.h"



namespace freegag
{

bool test_resource_cache_ownership()
{
    ScriptRuntimeRoot root{};
    auto *entry = add_owned_object(root.ownership.resource_cache_entries);
    entry->owned_data = { 1, 2, 3, 4 };
    entry->data = entry->owned_data.data();
    const void *published_data = entry->data;

    for(uint32_t index = 0; index < 64; ++index)
        add_owned_object(root.ownership.resource_cache_entries);
    if(entry->data != published_data || entry->owned_data.data() != published_data)
        return false;
    if(!remove_owned_object(root.ownership.resource_cache_entries, entry))
        return false;

    return root.ownership.resource_cache_entries.size() == 64;
}


bool test_runtime_string_ownership()
{
    ScriptRuntimeRoot root{};
    auto *tree = add_owned_object(root.ownership.trees);
    tree->name = "KITCHEN";
    tree->class_name = "INVENTORY_PACK";
    RuntimeTreeNode *published_tree = tree;
    auto *context = add_owned_object(root.ownership.parser_contexts);
    context->name = "KITCHEN";
    context->creation_text = "Gary";
    context->scratch_text = "VISIBLE";
    context->parser.name = context->name;
    context->parser.creation_text = &context->creation_text;
    context->parser.scratch_text = &context->scratch_text;
    const char *published_context_name = context->parser.name.data();
    auto *object = add_owned_object(root.ownership.script_objects);
    object->name = "Gary";
    object->field_names[0] = "VISIBLE";
    object->string_values[0] = "ON";
    auto *visual = add_owned_object(root.ownership.visual_objects);
    visual->name = "GaryMouse";
    visual->file_name = "MOUSE.RWV";
    auto *named = add_owned_object(root.ownership.named_nodes);
    named->name = "MMediaObjectsList";
    auto *entry = add_owned_object(root.ownership.resource_cache_entries);
    entry->name = "Gary";
    entry->full_name = "characters/Gary";
    auto *zone = add_owned_object(root.ownership.links_0084);
    zone->name = "KitchenDoor";
    auto *fixed_name = add_owned_object(root.ownership.fixed_name_nodes);
    fixed_name->serialized_value = "GARY.DE";
    auto *primary = add_owned_object(root.ownership.primary_resource_links);
    primary->file_name = "GARY.DE";
    auto *secondary = add_owned_object(root.ownership.secondary_resource_links);
    secondary->file_name = "MOUSE.DE";
    root.command_definitions[0].name = "IView";

    for(uint32_t index = 0; index < 64; ++index)
    {
        add_owned_object(root.ownership.trees);
        add_owned_object(root.ownership.parser_contexts);
        add_owned_object(root.ownership.script_objects);
        add_owned_object(root.ownership.visual_objects);
        add_owned_object(root.ownership.named_nodes);
        add_owned_object(root.ownership.resource_cache_entries);
        add_owned_object(root.ownership.links_0084);
        add_owned_object(root.ownership.fixed_name_nodes);
        add_owned_object(root.ownership.primary_resource_links);
        add_owned_object(root.ownership.secondary_resource_links);
    }
    if(tree != published_tree || tree->name != "KITCHEN" || tree->class_name != "INVENTORY_PACK")
        return false;
    if(context->parser.name.data() != published_context_name || context->parser.name != "KITCHEN" || *context->parser.creation_text != "Gary" || *context->parser.scratch_text != "VISIBLE")
        return false;
    if(object->name != "Gary" || object->field_names[0] != "VISIBLE" || object->string_values[0] != "ON")
        return false;
    if(visual->name != "GaryMouse" || visual->file_name != "MOUSE.RWV")
        return false;
    if(named->name != "MMediaObjectsList" || entry->name != "Gary" || entry->full_name != "characters/Gary")
        return false;
    if(zone->name != "KitchenDoor" || fixed_name->serialized_value != "GARY.DE" || primary->file_name != "GARY.DE" || secondary->file_name != "MOUSE.DE" || root.command_definitions[0].name != "IView")
        return false;
    if(!remove_owned_object(root.ownership.trees, tree))
        return false;

    return root.ownership.trees.size() == 64;
}


bool test_media_buffer_ownership()
{
    RuntimeMediaBackend backend{};
    std::array<uint8_t, 4> external_pixels{};
    backend.indexed_pixels = external_pixels.data();
    if(!backend.owned_indexed_pixels.empty())
        return false;

    backend.owned_indexed_pixels.resize(4);
    backend.indexed_pixels = backend.owned_indexed_pixels.data();
    backend.indexed_pixels[0] = 0x2a;
    backend.owned_indexed_pixels.resize(64);
    backend.indexed_pixels = backend.owned_indexed_pixels.data();
    if(backend.indexed_pixels[0] != 0x2a)
        return false;

    backend.owned_frame_buffer.resize(8);
    backend.frame_buffer = backend.owned_frame_buffer.data();
    backend.owned_audio_buffer.resize(8);
    backend.audio_buffer = backend.owned_audio_buffer.data();
    if(backend.frame_buffer == nullptr || backend.audio_buffer == nullptr)
        return false;

    backend.worker_thread.emplace([] {});
    backend.worker_thread->join();
    backend.worker_thread.reset();

    return true;
}


bool test_display_scene_ownership()
{
    DisplaySceneNode node{};
    auto *first = add_owned_object(node.owned_callbacks);
    first->callback = [name = std::string("KitchenDoor")](DisplayTraversalState &) { return name == "KitchenDoor" ? 1 : 0; };
    auto *second = add_owned_object(node.owned_callbacks);
    second->identity = 2;
    DisplayTraversalState traversal{};
    if(first->callback(traversal) != 1)
        return false;
    if(!remove_owned_object(node.owned_callbacks, first))
        return false;
    if(node.owned_callbacks.size() != 1 || node.owned_callbacks.front().get() != second)
        return false;

    auto pixels = std::make_unique<uint8_t[]>(16);
    uint8_t *pixel_view = pixels.get();
    node.owned_buffers.push_back(std::move(pixels));
    node.owned_buffers.push_back(std::make_unique<uint8_t[]>(8));
    if(pixel_view != node.owned_buffers.front().get())
        return false;

    return std::erase_if(node.owned_buffers, [pixel_view](const std::unique_ptr<uint8_t[]> &candidate) { return candidate.get() == pixel_view; }) == 1;
}

}


int main()
{
    if(!freegag::test_resource_cache_ownership())
    {
        std::cerr << "resource cache ownership test failed\n";
        return 1;
    }
    if(!freegag::test_runtime_string_ownership())
    {
        std::cerr << "runtime string ownership test failed\n";
        return 1;
    }
    if(!freegag::test_media_buffer_ownership())
    {
        std::cerr << "media buffer ownership test failed\n";
        return 1;
    }
    if(!freegag::test_display_scene_ownership())
    {
        std::cerr << "display scene ownership test failed\n";
        return 1;
    }

    return 0;
}
