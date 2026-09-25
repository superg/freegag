#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>
#include "extra/synthesized_resources.h"
#include "media_types.h"



namespace freegag
{

struct SynthesizedResourceExpectation
{
    std::string_view name;
    uint32_t type;
    std::string_view signature;
};


bool test_synthesized_resources()
{
    constexpr std::array expectations{
        SynthesizedResourceExpectation{ "GAGBOY.CFG",   RUNTIME_MEDIA_DATA_CONFIGURATION, "[CFG]" },
        SynthesizedResourceExpectation{ "SAVELOAD.CFG", RUNTIME_MEDIA_DATA_CONFIGURATION, "[CFG]" },
        SynthesizedResourceExpectation{ "SL-LEFT.BMP",  RUNTIME_MEDIA_DATA_BITMAP,        "BM"    },
        SynthesizedResourceExpectation{ "SL-LOAD.BMP",  RUNTIME_MEDIA_DATA_BITMAP,        "BM"    },
        SynthesizedResourceExpectation{ "SL-RIGHT.BMP", RUNTIME_MEDIA_DATA_BITMAP,        "BM"    },
        SynthesizedResourceExpectation{ "SL-SAVE.BMP",  RUNTIME_MEDIA_DATA_BITMAP,        "BM"    },
    };

    for(const SynthesizedResourceExpectation &expectation : expectations)
    {
        std::vector<uint8_t> data = synthesize_resource(expectation.name);
        if(data.size() < expectation.signature.size())
            return false;
        if(get_synthesized_resource_type(expectation.name) != expectation.type)
            return false;
        if(std::string_view((const char *)data.data(), expectation.signature.size()) != expectation.signature)
            return false;
    }

    std::vector<uint8_t> first = synthesize_resource("directory/sl-left.bmp");
    std::vector<uint8_t> second = synthesize_resource("SL-LEFT.BMP");
    if(first.empty() || first != second)
        return false;
    first[0] = 0;
    if(second[0] != 'B')
        return false;

    return synthesize_resource("UNKNOWN").empty() && get_synthesized_resource_type("UNKNOWN") == RUNTIME_MEDIA_DATA_UNKNOWN;
}

}


int main()
{
    if(!freegag::test_synthesized_resources())
    {
        std::cerr << "synthesized resource ownership test failed\n";
        return 1;
    }

    return 0;
}
