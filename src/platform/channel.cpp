#include "frameshift/channel.hpp"

#include <windows.h>

#include <stdexcept>
#include <type_traits>

#include "frameshift/platform.hpp"

namespace frameshift {

static_assert(std::is_trivially_copyable_v<Snapshot> && std::is_trivially_copyable_v<Command>);

struct Channel::Memory {
    Snapshot snapshot;
    Command command;
};

namespace {
constexpr DWORD publisher_wait_ms = 5;  // the publisher is the scheduling thread, which must not stall
constexpr const wchar_t* memory_name = L"Local\\FrameShift.State.1";
constexpr const wchar_t* mutex_name = L"Local\\FrameShift.Lock.1";
constexpr const wchar_t* owner_name = L"Local\\FrameShift.Publisher.1";

class Guard {
public:
    explicit Guard(HANDLE mutex, DWORD timeout_ms = 1000) : mutex_(mutex) {
        // An abandoned mutex still grants ownership; every write replaces a whole struct.
        const DWORD result = WaitForSingleObject(mutex, timeout_ms);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) throw std::runtime_error("the FrameShift channel is locked");
    }
    ~Guard() { ReleaseMutex(mutex_); }

private:
    HANDLE mutex_;
};
}  // namespace

Channel::Channel(Role role) {
    mutex_ = CreateMutexW(nullptr, FALSE, mutex_name);
    if (!mutex_) throw std::runtime_error("cannot create the FrameShift channel");
    if (role == Role::viewer) { attach(); return; }
    owner_ = CreateMutexW(nullptr, TRUE, owner_name);
    if (!owner_ || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (owner_) CloseHandle(owner_);
        CloseHandle(mutex_);
        throw std::runtime_error("another FrameShift scheduler is already running");
    }
    mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Memory), memory_name);
    if (mapping_) memory_ = static_cast<Memory*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Memory)));
    if (!memory_) {
        if (mapping_) CloseHandle(mapping_);
        CloseHandle(owner_);
        CloseHandle(mutex_);
        throw std::runtime_error("cannot map the FrameShift channel");
    }
    Guard guard(mutex_);
    *memory_ = {};
}

Channel::~Channel() {
    if (memory_) {
        if (owner_) {
            try { Guard guard(mutex_); memory_->snapshot = {}; } catch (const std::exception&) {}
        }
        UnmapViewOfFile(memory_);
    }
    if (mapping_) CloseHandle(mapping_);
    if (owner_) CloseHandle(owner_);
    CloseHandle(mutex_);
}

bool Channel::attach() {
    if (memory_) return true;
    mapping_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, memory_name);
    if (!mapping_) return false;
    memory_ = static_cast<Memory*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Memory)));
    if (memory_) return true;
    CloseHandle(mapping_);
    mapping_ = nullptr;
    return false;
}

void Channel::publish(const Snapshot& snapshot) {
    Guard guard(mutex_, publisher_wait_ms);
    memory_->snapshot = snapshot;
    memory_->snapshot.updated_s = static_cast<double>(clock_ns()) / 1e9;
}

std::optional<Snapshot> Channel::read() {
    if (!attach()) return std::nullopt;
    Snapshot copy;
    {
        Guard guard(mutex_);
        copy = memory_->snapshot;
    }
    const bool fresh = static_cast<double>(clock_ns()) / 1e9 - copy.updated_s < 3;
    if (!copy.publisher || copy.version != Snapshot::current_version || !fresh) return std::nullopt;
    return copy;
}

Command Channel::command() {
    if (!attach()) return {};
    Guard guard(mutex_, owner_ ? publisher_wait_ms : 1000);
    Command copy = memory_->command;
    copy.policy[sizeof copy.policy - 1] = copy.prompt[sizeof copy.prompt - 1] = 0;  // written by another process
    return copy;
}

void Channel::write(const Command& command) {
    if (!attach()) return;
    Guard guard(mutex_);
    memory_->command = command;
}

}  // namespace frameshift
