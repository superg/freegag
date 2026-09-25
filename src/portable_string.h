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


inline int compare_ascii_case_insensitive(const char *left, const char *right)
{
    if(left == nullptr || right == nullptr)
        return left == right ? 0 : (left == nullptr ? -1 : 1);
    while(*left != '\0' && *right != '\0')
    {
        const int left_character = std::tolower((unsigned char)*left);
        const int right_character = std::tolower((unsigned char)*right);
        if(left_character != right_character)
            return left_character < right_character ? -1 : 1;
        ++left;
        ++right;
    }
    if(*left == *right)
        return 0;

    return *left == '\0' ? -1 : 1;
}


inline int compare_ascii_case_insensitive(const char *left, const char *right, size_t count)
{
    for(size_t index = 0; index < count; ++index)
    {
        const unsigned char left_character = (unsigned char)left[index];
        const unsigned char right_character = (unsigned char)right[index];
        const int left_folded = std::tolower(left_character);
        const int right_folded = std::tolower(right_character);
        if(left_folded != right_folded)
            return left_folded < right_folded ? -1 : 1;
        if(left_character == '\0')
            return 0;
    }

    return 0;
}

}
