#include "frameshift/config.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <stdexcept>

namespace frameshift {
namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

double number(const std::string& name, const std::string& text) {
    size_t used = 0;
    double value = NAN;
    try { value = std::stod(text, &used); } catch (const std::exception&) {}
    if (text.empty() || used != text.size() || !std::isfinite(value))
        throw std::invalid_argument(name + " needs a number, got '" + text + "'");
    return value;
}

int integer(const std::string& name, const std::string& text) {
    const double value = number(name, text);
    if (value != std::floor(value) || std::abs(value) > 1e9) throw std::invalid_argument(name + " needs an integer, got '" + text + "'");
    return static_cast<int>(value);
}

bool boolean(const std::string& name, const std::string& text) {
    if (text == "true" || text == "1") return true;
    if (text == "false" || text == "0") return false;
    throw std::invalid_argument(name + " needs true or false, got '" + text + "'");
}

using Setter = std::function<void(Settings&, const std::string&, const std::string&)>;

const std::map<std::string, Setter>& setters() {
    using S = Settings;
    using T = const std::string&;
    static const std::map<std::string, Setter> table{
        {"policy", [](S& s, T, T v) { s.policy.name = v; }},
        {"target-fps", [](S& s, T n, T v) { s.policy.target_fps = number(n, v); }},
        {"interval-ms", [](S& s, T n, T v) { s.policy.interval_ms = number(n, v); }},
        {"duty", [](S& s, T n, T v) { s.policy.duty = number(n, v); }},
        {"min-share", [](S& s, T n, T v) { s.policy.min_share = number(n, v); }},
        {"max-share", [](S& s, T n, T v) { s.policy.max_share = number(n, v); }},
        {"margin-ms", [](S& s, T n, T v) { s.policy.margin_ms = number(n, v); }},
        {"burst-ms", [](S& s, T n, T v) { s.policy.burst_ms = number(n, v); }},
        {"max-units", [](S& s, T n, T v) { s.policy.max_units = integer(n, v); }},
        {"predictor", [](S& s, T, T v) { s.policy.predictor = v; }},
        {"model", [](S& s, T, T v) { s.model.path = v; }},
        {"context", [](S& s, T n, T v) { s.model.context = integer(n, v); }},
        {"layers-per-unit", [](S& s, T n, T v) { s.model.layers_per_unit = integer(n, v); }},
        {"reserve-mb", [](S& s, T n, T v) { s.model.reserve_mb = integer(n, v); }},
        {"blocking-sync", [](S& s, T n, T v) { s.model.blocking_sync = s.compute.blocking_sync = boolean(n, v); }},
        {"unit-ms", [](S& s, T n, T v) { s.compute.unit_ms = number(n, v); }},
        {"buffer-mb", [](S& s, T n, T v) { s.compute.megabytes = integer(n, v); }},
        {"process", [](S& s, T, T v) { s.process = v; }},
        {"pid", [](S& s, T n, T v) {
             const int pid = integer(n, v);
             if (pid <= 0) throw std::invalid_argument("pid must be positive");
             s.pid = static_cast<unsigned>(pid);
         }},
        {"adapter", [](S& s, T, T v) { s.adapter = v; }},
        {"gpu-priority", [](S& s, T, T v) { s.gpu_priority = v; }},
        {"prompt", [](S& s, T, T v) { s.prompt = v; }},
        {"max-tokens", [](S& s, T n, T v) { s.max_tokens = integer(n, v); }},
        {"chat", [](S& s, T n, T v) { s.chat = boolean(n, v); }},
        {"loop", [](S& s, T n, T v) { s.loop = boolean(n, v); }},
        {"seconds", [](S& s, T n, T v) { s.seconds = number(n, v); }},
        {"json", [](S& s, T n, T v) { s.json = boolean(n, v); }},
        {"trace", [](S& s, T, T v) { s.trace = v; }},
    };
    return table;
}

}  // namespace

const std::vector<std::string>& Settings::names() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> n;
        for (const auto& [name, setter] : setters()) n.push_back(name);
        return n;
    }();
    return all;
}

void Settings::set(const std::string& name, const std::string& value) {
    const auto found = setters().find(name);
    if (found == setters().end()) throw std::invalid_argument("unknown setting: " + name);
    found->second(*this, name, value);
}

void Settings::load(const std::string& path) {
    std::ifstream file(path);
    if (!file) throw std::invalid_argument("cannot read " + path);
    std::string line;
    for (int row = 1; std::getline(file, line); ++row) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const auto equals = line.find('=');
        try {
            if (equals == std::string::npos) throw std::invalid_argument("expected name = value");
            set(trim(line.substr(0, equals)), trim(line.substr(equals + 1)));
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument(path + ":" + std::to_string(row) + ": " + e.what());
        }
    }
}

void Settings::validate() const {
    policy.validate();
    const auto require = [](bool ok, const char* message) { if (!ok) throw std::invalid_argument(message); };
    require(model.context >= 2, "context must be at least 2");
    require(model.layers_per_unit >= 1, "layers-per-unit must be at least 1");
    require(model.reserve_mb >= 0, "reserve-mb must not be negative");
    require(compute.unit_ms > 0 && compute.unit_ms <= 1000, "unit-ms must be between 0 and 1000");
    require(compute.megabytes >= 1 && compute.megabytes <= 4096, "buffer-mb must be between 1 and 4096");
    require(max_tokens >= 1, "max-tokens must be at least 1");
    require(seconds >= 0, "seconds must not be negative");
    require(!(pid && !process.empty()), "use either pid or process, not both");
    require(gpu_priority == "idle" || gpu_priority == "below_normal" || gpu_priority == "normal",
            "gpu-priority must be idle, below_normal or normal");
    require(!loop || seconds > 0, "loop needs a time limit (seconds)");
}

size_t complete_utf8(const std::string& text) {
    // Find the first byte of the last character and see whether all of it is there.
    size_t start = text.size();
    while (start > 0 && text.size() - start < 4) {
        const auto byte = static_cast<unsigned char>(text[--start]);
        if ((byte & 0xC0) == 0x80) continue;
        const size_t length = byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 1;
        return start + length > text.size() ? start : text.size();
    }
    return text.size();  // not UTF-8; there is nothing to wait for
}

std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", c);
            out += code;
        } else out += c;
    }
    return out + '"';
}

}  // namespace frameshift
