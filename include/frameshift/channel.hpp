#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace frameshift {

// Fixed-layout state exchanged between a running scheduler and local viewers.
// Plain data only: viewers may be built separately, so `version` is checked.
struct Snapshot {
    static constexpr std::uint32_t current_version = 1;
    static constexpr int points = 240;
    std::uint32_t version = current_version;
    std::uint32_t publisher = 0, foreground = 0;  // process ids
    char process[64] = "", policy[24] = "", reason[32] = "", gpu[64] = "";
    double updated_s = 0;       // steady clock, to detect a stalled publisher
    double target_fps = 0, uptime_s = 0;
    double tokens_per_second = 0;         // over the last few seconds
    double first_token_ms = -1, token_gap_p50_ms = -1, token_gap_p99_ms = -1;  // -1: unknown
    double gpu_share = 0, cpu_share = 0, share_target = -1;
    double interval_p50_ms = -1, interval_p95_ms = -1, interval_p99_ms = -1, missed_pct = -1;
    double temperature_c = -1, power_w = -1, memory_used_mb = -1, memory_total_mb = -1, utilization = -1;
    std::int64_t tokens = 0, frames = 0;
    std::int32_t telemetry_valid = 0, paused = 0, generating = 0, interval_count = 0, rate_count = 0;
    float intervals_ms[points] = {}, spans_ms[points] = {}, rates[points] = {};
    char text[4096] = "";       // most recent reply, UTF-8, may start mid-reply
};

struct Command {
    std::uint32_t version = Snapshot::current_version;
    std::uint32_t serial = 0;       // increases with every change
    std::int32_t paused = 0, stop = 0;
    double target_fps = 0;          // 0: unchanged
    char policy[24] = "";           // empty: unchanged
    std::uint32_t prompt_serial = 0;
    char prompt[2048] = "";
};

// Named shared memory, visible to the current user's session only. Calls throw if
// another process holds the lock too long; a publisher gives up after 5 ms.
class Channel {
public:
    enum class Role { publisher, viewer };
    explicit Channel(Role role);  // a second publisher throws; a missing one does not
    ~Channel();
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    void publish(const Snapshot& snapshot);
    std::optional<Snapshot> read();          // empty when no publisher is alive
    Command command();
    template <class F> void send(F&& change) {
        Command c = command();
        change(c);
        ++c.serial;
        write(c);
    }

private:
    struct Memory;
    void write(const Command& command);
    bool attach();
    void* mapping_ = nullptr;
    void* mutex_ = nullptr;
    void* owner_ = nullptr;
    Memory* memory_ = nullptr;
};

}  // namespace frameshift
