#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>



namespace flc_animation_tool::custom_codec
{

struct Match
{
    uint32_t source{};
    uint32_t count{};
};

// Recovered from the game's streams. These are deliberately not an ordinary
// longest-match search: changing the tree ordering changes the encoded bytes.
inline std::vector<Match> find_matches(std::span<const uint8_t> pixels, uint32_t width)
{
    if(width == 0 || width > 1024 || pixels.size() % width != 0 || pixels.size() / width > 65535)
        throw std::runtime_error("invalid custom compression dimensions");
    struct Node
    {
        int32_t left = -1;
        int32_t right = -1;
    };
    std::vector<Node> nodes(width * 128);
    std::vector<Match> matches(pixels.size());
    std::array<int32_t, 256> roots;
    const uint32_t block_size = width * 128;
    for(uint32_t position = 0; position < pixels.size(); ++position)
    {
        if(position % block_size == 0)
        {
            roots.fill(-1);
            std::fill(nodes.begin(), nodes.end(), Node{});
        }
        const uint32_t x = position % width;
        int32_t &root = roots[pixels[position]];
        int32_t candidate = root;
        int32_t parent = -1;
        bool right = false;
        Match best;
        while(candidate >= 0)
        {
            const uint32_t source = static_cast<uint32_t>(candidate);
            const uint32_t limit = std::min({ 31u, width - x, width - source % width, position - source });
            uint32_t count = 1;
            while(count < limit && pixels[position + count] == pixels[source + count])
                ++count;
            if(count >= best.count)
                best = { source, count };
            if(count == 31)
                break;

            // The original comparison is an eight-bit signed subtraction. A
            // comparison truncated at the current position sorts to the right.
            const uint8_t difference = count == limit ? 0 : static_cast<uint8_t>(pixels[position + count] - pixels[source + count]);
            right = difference < 128;
            parent = candidate;
            const Node &node = nodes[source % block_size];
            candidate = right ? node.right : node.left;
        }
        Node &inserted = nodes[position % block_size];
        if(candidate >= 0)
        {
            inserted = nodes[static_cast<uint32_t>(candidate) % block_size];
            // The historical writer overwrites the RIGHT link on a complete
            // match, even if it reached this node through the left link. Keep
            // the parent from this traversal: nodes can consequently be shared.
            right = true;
        }
        if(parent < 0)
            root = static_cast<int32_t>(position);
        else
        {
            Node &node = nodes[static_cast<uint32_t>(parent) % block_size];
            (right ? node.right : node.left) = static_cast<int32_t>(position);
        }
        matches[position] = best;
    }
    return matches;
}


inline std::vector<uint8_t> encode_lines(std::span<const uint8_t> pixels, uint32_t width, std::span<const uint8_t> previous = {})
{
    const bool counted = !previous.empty();
    if(counted && previous.size() != pixels.size())
        throw std::runtime_error("invalid custom delta dimensions");
    const std::vector<Match> matches = find_matches(pixels, width);
    std::vector<uint8_t> output;
    for(uint32_t row = 0; row < pixels.size() / width; ++row)
    {
        const size_t count_offset = output.size();
        if(counted)
            output.resize(output.size() + 2);
        uint16_t packets = 0;
        uint32_t written = 0;
        size_t last_packet = 0;
        uint32_t last_before = 0;
        uint8_t last_kind = 255;
        uint32_t last_count = 0;
        const auto emit = [&](uint8_t kind, uint32_t x, uint32_t count, uint32_t source, uint8_t value)
        {
            uint32_t first = 0, last = count;
            const uint32_t offset = row * width + x;
            if(counted)
            {
                // The counted writer trims unchanged edges, but its compact
                // three-pixel opcode has no length field and stays intact.
                while(first < last && pixels[offset + first] == previous[offset + first])
                    ++first;
                if(first == last)
                    return;
                if(kind == 2)
                    first = 0;
                else
                    while(pixels[offset + last - 1] == previous[offset + last - 1])
                        --last;
                while(x + first - written > 255)
                {
                    output.push_back(255);
                    output.push_back(0x40);
                    ++packets;
                    written += 255;
                }
            }
            last_packet = output.size();
            last_before = written;
            last_kind = kind;
            last_count = last - first;
            if(counted)
            {
                output.push_back(static_cast<uint8_t>(x + first - written));
                ++packets;
            }
            const uint32_t kept = last - first;
            if(kind == 0)
            {
                output.push_back(static_cast<uint8_t>(kept));
                output.push_back(value);
            }
            else if(kind == 1)
            {
                output.push_back(static_cast<uint8_t>(0x40 | kept));
                output.insert(output.end(), pixels.begin() + offset + first, pixels.begin() + offset + last);
            }
            else
            {
                const uint32_t source_x = source % width + first;
                const uint32_t back = row - source / width;
                const uint32_t reference = kind == 2 ? (back << 9 | source_x) : (back << 15 | source_x << 5 | kept);
                if(kind == 2)
                {
                    output.push_back(static_cast<uint8_t>(0x80 | reference >> 8));
                    output.push_back(static_cast<uint8_t>(reference));
                }
                else
                {
                    output.push_back(static_cast<uint8_t>(0xc0 | reference >> 16));
                    output.push_back(static_cast<uint8_t>(reference >> 8));
                    output.push_back(static_cast<uint8_t>(reference));
                }
            }
            written = x + last;
        };
        uint32_t literal = 0, run = 0, start = 0;
        uint8_t run_value = 0;
        const auto flush = [&]()
        {
            const uint32_t size = literal != 0 ? literal : run;
            for(uint32_t offset = 0; offset < size; offset += 63)
                emit(literal != 0 ? 1 : 0, start + offset, std::min(63u, size - offset), 0, run_value);
            literal = run = 0;
        };
        for(uint32_t x = 0; x < width;)
        {
            const uint32_t position = row * width + x;
            const Match match = matches[position];
            const uint32_t count = match.count >= 3 ? match.count : 1;
            const uint8_t value = pixels[position];
            if(count >= 3)
            {
                const bool homogeneous = std::all_of(pixels.begin() + position, pixels.begin() + position + count, [value](uint8_t pixel) { return pixel == value; });
                if(homogeneous)
                {
                    if(run == 0 || run_value != value)
                    {
                        flush();
                        start = x;
                        run_value = value;
                    }
                    run += count;
                }
                else
                {
                    flush();
                    const bool short_reference = count == 3 && match.source % width < 512 && row - match.source / width < 32;
                    emit(short_reference ? 2 : 3, x, count, match.source, 0);
                }
            }
            else if(run != 0 && run_value == value)
            {
                ++run;
            }
            else if(literal != 0 && pixels[position - 1] == value)
            {
                --literal;
                flush();
                start = x - 1;
                run_value = value;
                run = 2;
            }
            else
            {
                if(run != 0)
                {
                    flush();
                    if(counted && last_kind == 0 && last_count <= 3 && written == x)
                    {
                        // A following raw byte folds a short run back into the
                        // literal accumulator before that accumulator is trimmed.
                        output.resize(last_packet);
                        --packets;
                        written = last_before;
                        start = x - last_count;
                        literal = last_count;
                        last_kind = 255;
                    }
                }
                if(literal == 0)
                    start = x;
                ++literal;
            }
            x += count;
        }
        flush();
        if(counted)
        {
            output[count_offset] = static_cast<uint8_t>(packets);
            output[count_offset + 1] = static_cast<uint8_t>(packets >> 8);
        }
    }
    return output;
}

}
