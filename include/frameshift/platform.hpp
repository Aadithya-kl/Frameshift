#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "frameshift/tracker.hpp"

namespace frameshift {

Nanos clock_ns();                 // steady clock, the QueryPerformanceCounter timeline
std::int64_t clock_frequency();   // QPC ticks per second, for aligning external traces
double process_cpu_seconds();

// Sleeps with sub-millisecond resolution where Windows supports it.
class Sleeper {
public:
    Sleeper();
    ~Sleeper();
    Sleeper(const Sleeper&) = delete;
    Sleeper& operator=(const Sleeper&) = delete;
    void sleep(Nanos duration);

private:
    void* timer_;
};

struct Adapter {
    std::string name;
    std::uint32_t vendor = 0;
    std::uint64_t dedicated_bytes = 0;
    std::uint64_t luid = 0;
};
std::vector<Adapter> list_adapters();

std::uint32_t find_process(const std::string& executable);  // 0 if not running
std::uint32_t focused_process();
std::string process_name(std::uint32_t pid);

// Asks Windows to favour other processes on the GPU. Returns false if refused.
// Accepts idle, below_normal, normal; raising priority is deliberately not offered.
bool set_gpu_priority(const std::string& level);

// Reads the kernel's per-process GPU queue counters, the source behind Task
// Manager's GPU column. Needs no elevation, injection or cooperation.
class QueueCounters {
public:
    struct Sample { std::uint64_t submitted, completed, running_100ns; };
    explicit QueueCounters(const Adapter& adapter);
    ~QueueCounters();
    QueueCounters(const QueueCounters&) = delete;
    QueueCounters& operator=(const QueueCounters&) = delete;
    enum class Access { ready, no_gpu_work, gone, denied };
    Access open(std::uint32_t pid);
    void close();
    std::optional<Sample> read() const;
    bool alive() const;
    size_t engines() const { return nodes_.size(); }

private:
    std::uint64_t luid_;
    std::vector<std::uint32_t> nodes_;
    void* process_ = nullptr;
};

// Missing sensors stay empty. They are never reported as zero.
struct Sensors {
    std::optional<unsigned> temperature_c, core_mhz, memory_mhz, utilization;
    std::optional<double> power_w;
    std::optional<std::uint64_t> memory_used, memory_total;
    std::string driver, name;
};
class SensorReader {
public:
    SensorReader();
    ~SensorReader();
    SensorReader(const SensorReader&) = delete;
    SensorReader& operator=(const SensorReader&) = delete;
    std::optional<Sensors> read() const;

private:
    struct Library;
    std::unique_ptr<Library> library_;
};

}  // namespace frameshift
