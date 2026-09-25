#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string_view>



namespace freegag
{

inline bool strings_equal_case_insensitive(std::string_view left, std::string_view right)
{
    return std::equal(left.cbegin(), left.cend(), right.cbegin(), right.cend(),
        [](char left_character, char right_character) { return std::tolower((unsigned char)left_character) == std::tolower((unsigned char)right_character); });
}


inline int compare_ascii_case_insensitive(std::string_view left, std::string_view right)
{
    const size_t common_size = std::min(left.size(), right.size());
    for(size_t index = 0; index < common_size; ++index)
    {
        const int left_character = std::tolower((unsigned char)left[index]);
        const int right_character = std::tolower((unsigned char)right[index]);
        if(left_character != right_character)
            return left_character < right_character ? -1 : 1;
    }
    if(left.size() == right.size())
        return 0;

    return left.size() < right.size() ? -1 : 1;
}

}
