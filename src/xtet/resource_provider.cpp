#include "resource_provider.h"
#include <filesystem>
#include <fstream>
#include <limits>
#include <system_error>



namespace xtet
{

bool load_sfs_from_working_directory(const std::filesystem::path &sfs_path, std::vector<uint8_t> &bytes, std::string &error)
{
    bytes.clear();
    error.clear();
    if(sfs_path.empty())
    {
        error = "No XTET SFS filename was supplied.";
        return false;
    }
    const std::string display_name = sfs_path.generic_string();
    std::error_code size_error;
    const uintmax_t payload_size = std::filesystem::file_size(sfs_path, size_error);
    if(size_error)
    {
        error = "Unable to open " + display_name + " in the working directory.";
        return false;
    }
    if(payload_size == 0)
    {
        error = display_name + " in the working directory is empty.";
        return false;
    }
    if(payload_size > bytes.max_size() || payload_size > (uintmax_t)(std::numeric_limits<std::streamsize>::max)())
    {
        error = display_name + " is too large to load.";
        return false;
    }

    bytes.resize((size_t)payload_size);
    std::ifstream stream(sfs_path, std::ios::binary);
    if(!stream || !stream.read((char *)bytes.data(), (std::streamsize)bytes.size()))
    {
        bytes.clear();
        error = "Unable to read " + display_name + " in the working directory.";
        return false;
    }

    return true;
}

}
