#pragma once

#include <map>
#include <string>
#include <vector>

#include "frameshift/backend.hpp"
#include "frameshift/policy.hpp"

namespace frameshift {

// Settings shared by the command line and by configuration files. A file holds
// one "name = value" per line, with # comments; names equal the long options.
struct Settings {
    PolicyConfig policy;
    ModelOptions model;
    ComputeOptions compute;
    std::string process;       // executable name of the foreground application
    unsigned pid = 0;
    std::string adapter = "NVIDIA";
    std::string gpu_priority = "normal";
    std::string prompt = "Explain in simple terms how a GPU schedules work.";
    int max_tokens = 256;
    bool chat = true;
    bool loop = false;         // restart generation until the time limit
    double seconds = 0;
    bool json = false;
    std::string trace;         // CSV of submitted units

    void set(const std::string& name, const std::string& value);  // throws std::invalid_argument
    void load(const std::string& path);                            // throws with path and line
    void validate() const;
    static const std::vector<std::string>& names();
};

std::string json_string(const std::string& text);  // quoted and escaped
size_t complete_utf8(const std::string& text);     // bytes before an unfinished last character

}  // namespace frameshift
