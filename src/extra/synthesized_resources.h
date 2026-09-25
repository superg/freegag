#pragma once

#include <cstdint>
#include <string_view>
#include <vector>



namespace freegag
{

uint32_t get_synthesized_resource_type(std::string_view name);
std::vector<uint8_t> synthesize_resource(std::string_view name);

}
