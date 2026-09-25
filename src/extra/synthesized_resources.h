#pragma once

#include <cstdint>
#include <vector>



namespace freegag
{

uint32_t get_synthesized_resource_type(const char *name);
std::vector<uint8_t> synthesize_resource(const char *name);

}
