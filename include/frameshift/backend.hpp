#pragma once

#include <memory>
#include <string>
#include "frameshift/unit_cost.hpp"

namespace frameshift {

// GPU work divided into short units. A backend is used from one thread. Between
// two run() calls it holds no GPU work, which is where pausing is safe.
class Backend {
public:
    virtual ~Backend() = default;
    virtual int kinds() const = 0;        // length of the unit cycle
    virtual int next_kind() const = 0;    // position in the cycle
    virtual int units_available() const = 0;  // 0 when all work is done
    virtual void run(int units) = 0;      // submit and wait; throws on device errors
    virtual void calibrate(UnitCost& cost) = 0;  // runs and times each kind alone, changes no visible state
    virtual std::string describe() const = 0;
};

struct GeneratedToken {
    std::string text;
    int id = 0;
};

class LanguageBackend : public Backend {
public:
    // Replaces any generation in progress. Throws if the prompt does not fit.
    virtual void begin(const std::string& prompt, int max_tokens, bool chat) = 0;
    virtual void cancel() = 0;
    virtual int prompt_tokens() const = 0;
    virtual bool take_token(GeneratedToken& token) = 0;  // true at most once per finished step
};

struct ModelOptions {
    std::string path;
    int context = 1024;
    int layers_per_unit = 2;
    int reserve_mb = 512;  // VRAM left free, checked before loading
    bool blocking_sync = true;
};

struct ComputeOptions {
    double unit_ms = .5;
    int megabytes = 64;
    bool blocking_sync = true;
};

std::unique_ptr<LanguageBackend> make_language_backend(const ModelOptions& options);
std::unique_ptr<Backend> make_compute_backend(const ComputeOptions& options);

}  // namespace frameshift
