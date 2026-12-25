#include "frameshift/platform.hpp"

#include <windows.h>
#include <dxgi1_6.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

using NTSTATUS = LONG;
#pragma warning(push)
#pragma warning(disable : 4201)  // unnamed structs in the kernel interface header
#include <d3dkmthk.h>
#pragma warning(pop)

namespace frameshift {
namespace {

std::string narrow(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

LUID unpack(std::uint64_t value) {
    return {static_cast<DWORD>(value), static_cast<LONG>(value >> 32)};
}

}  // namespace

std::int64_t clock_frequency() {
    static const std::int64_t frequency = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    return frequency;
}

Nanos clock_ns() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    const std::int64_t f = clock_frequency();
    return t.QuadPart / f * 1'000'000'000 + t.QuadPart % f * 1'000'000'000 / f;
}

double process_cpu_seconds() {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
    const auto value = [](FILETIME t) { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double>(value(kernel) + value(user)) * 1e-7;
}

Sleeper::Sleeper() : timer_(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)) {
    if (!timer_) timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    if (!timer_) throw std::runtime_error("cannot create a timer");
}
Sleeper::~Sleeper() { CloseHandle(timer_); }
void Sleeper::sleep(Nanos duration) {
    LARGE_INTEGER due;
    due.QuadPart = -std::max<Nanos>(1, duration / 100);
    if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 1000);
}

std::vector<Adapter> list_adapters() {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) throw std::runtime_error("DXGI is unavailable");
    std::vector<Adapter> found;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        if (FAILED(adapter->GetDesc1(&d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        found.push_back({narrow(d.Description), d.VendorId, d.DedicatedVideoMemory,
                         (static_cast<std::uint64_t>(static_cast<std::uint32_t>(d.AdapterLuid.HighPart)) << 32) | d.AdapterLuid.LowPart});
    }
    return found;
}

std::uint32_t find_process(const std::string& executable) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    std::uint32_t pid = 0;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !pid; more = Process32NextW(snapshot, &entry))
        if (_stricmp(narrow(entry.szExeFile).c_str(), executable.c_str()) == 0) pid = entry.th32ProcessID;
    CloseHandle(snapshot);
    return pid;
}

std::uint32_t focused_process() {
    DWORD pid = 0;
    if (const HWND window = GetForegroundWindow()) GetWindowThreadProcessId(window, &pid);
    return pid == GetCurrentProcessId() ? 0 : pid;
}

std::string process_name(std::uint32_t pid) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[1024];
    DWORD size = 1024;
    const BOOL ok = QueryFullProcessImageNameW(process, 0, path, &size);
    CloseHandle(process);
    if (!ok) return {};
    const wchar_t* slash = wcsrchr(path, L'\\');
    return narrow(slash ? slash + 1 : path);
}

bool set_gpu_priority(const std::string& level) {
    D3DKMT_SCHEDULINGPRIORITYCLASS value;
    if (level == "idle") value = D3DKMT_SCHEDULINGPRIORITYCLASS_IDLE;
    else if (level == "below_normal") value = D3DKMT_SCHEDULINGPRIORITYCLASS_BELOW_NORMAL;
    else if (level == "normal") value = D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL;
    else throw std::invalid_argument("unknown GPU priority: " + level);
    return D3DKMTSetProcessSchedulingPriorityClass(GetCurrentProcess(), value) >= 0;
}

QueueCounters::QueueCounters(const Adapter& adapter) : luid_(adapter.luid) {
    D3DKMT_QUERYSTATISTICS query{};
    query.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    query.AdapterLuid = unpack(luid_);
    if (D3DKMTQueryStatistics(&query) < 0) throw std::runtime_error("GPU queue counters are unavailable");
    const UINT count = query.QueryResult.AdapterInformation.NodeCount;

    D3DKMT_OPENADAPTERFROMLUID opened{};
    opened.AdapterLuid = unpack(luid_);
    if (D3DKMTOpenAdapterFromLuid(&opened) < 0) throw std::runtime_error("cannot open the graphics adapter");
    for (UINT node = 0; node < count; ++node) {
        D3DKMT_NODEMETADATA data{};
        data.NodeOrdinalAndAdapterIndex = node;
        D3DKMT_QUERYADAPTERINFO info{};
        info.hAdapter = opened.hAdapter;
        info.Type = KMTQAITYPE_NODEMETADATA;
        info.pPrivateDriverData = &data;
        info.PrivateDriverDataSize = sizeof data;
        if (D3DKMTQueryAdapterInfo(&info) >= 0 && data.NodeData.EngineType == DXGK_ENGINE_TYPE_3D) nodes_.push_back(node);
    }
    D3DKMT_CLOSEADAPTER closing{opened.hAdapter};
    D3DKMTCloseAdapter(&closing);
    if (nodes_.empty()) throw std::runtime_error("the adapter reports no 3D engine");
}
QueueCounters::~QueueCounters() { close(); }

void QueueCounters::close() {
    if (process_) CloseHandle(process_);
    process_ = nullptr;
}

QueueCounters::Access QueueCounters::open(std::uint32_t pid) {
    close();
    process_ = OpenProcess(PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!process_) return GetLastError() == ERROR_ACCESS_DENIED ? Access::denied : Access::gone;
    if (read()) return Access::ready;
    close();  // the kernel keeps no GPU statistics for a process without a GPU context
    return Access::no_gpu_work;
}

bool QueueCounters::alive() const { return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT; }

std::optional<QueueCounters::Sample> QueueCounters::read() const {
    if (!process_) return std::nullopt;
    Sample total{};
    for (const std::uint32_t node : nodes_) {
        D3DKMT_QUERYSTATISTICS query{};
        query.Type = D3DKMT_QUERYSTATISTICS_PROCESS_NODE;
        query.AdapterLuid = unpack(luid_);
        query.hProcess = process_;
        query.QueryProcessNode.NodeId = node;
        if (D3DKMTQueryStatistics(&query) < 0) return std::nullopt;
        const auto& result = query.QueryResult.ProcessNodeInformation;
        const auto& render = result.PacketStatistics.QueuePacket[D3DKMT_RenderCommandBuffer];
        total.submitted += render.PacketSubmited;
        total.completed += render.PacketCompleted;
        total.running_100ns += static_cast<std::uint64_t>(result.RunningTime.QuadPart);
    }
    return total;
}

// NVML ships with the driver. Loading it at run time keeps the CPU-only build
// free of the CUDA toolkit; the few entry points used have a stable C ABI.
struct SensorReader::Library {
    using Device = void*;
    struct Memory { unsigned long long total, free, used; };
    struct Rates { unsigned gpu, memory; };
    HMODULE module = nullptr;
    Device device = nullptr;
    int (*shutdown)() = nullptr;
    int (*temperature)(Device, int, unsigned*) = nullptr;
    int (*clock)(Device, int, unsigned*) = nullptr;
    int (*power)(Device, unsigned*) = nullptr;
    int (*memory)(Device, Memory*) = nullptr;
    int (*rates)(Device, Rates*) = nullptr;
    int (*name)(Device, char*, unsigned) = nullptr;
    int (*driver)(char*, unsigned) = nullptr;
    template <class F> void load(F& f, const char* symbol) {
        f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module, symbol)));
    }
    ~Library() {
        if (device && shutdown) shutdown();
        if (module) FreeLibrary(module);
    }
};

SensorReader::SensorReader() : library_(std::make_unique<Library>()) {
    Library& l = *library_;
    l.module = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!l.module) return;
    int (*init)() = nullptr;
    int (*handle)(unsigned, Library::Device*) = nullptr;
    l.load(init, "nvmlInit_v2");
    l.load(handle, "nvmlDeviceGetHandleByIndex_v2");
    l.load(l.shutdown, "nvmlShutdown");
    l.load(l.temperature, "nvmlDeviceGetTemperature");
    l.load(l.clock, "nvmlDeviceGetClockInfo");
    l.load(l.power, "nvmlDeviceGetPowerUsage");
    l.load(l.memory, "nvmlDeviceGetMemoryInfo");
    l.load(l.rates, "nvmlDeviceGetUtilizationRates");
    l.load(l.name, "nvmlDeviceGetName");
    l.load(l.driver, "nvmlSystemGetDriverVersion");
    if (init && handle && init() == 0 && handle(0, &l.device) != 0) {
        l.device = nullptr;
        if (l.shutdown) l.shutdown();
    }
}
SensorReader::~SensorReader() = default;

std::optional<Sensors> SensorReader::read() const {
    const Library& l = *library_;
    if (!l.device) return std::nullopt;
    Sensors s;
    unsigned value = 0;
    if (l.temperature && l.temperature(l.device, 0, &value) == 0) s.temperature_c = value;
    if (l.clock && l.clock(l.device, 0, &value) == 0) s.core_mhz = value;
    if (l.clock && l.clock(l.device, 2, &value) == 0) s.memory_mhz = value;
    if (l.power && l.power(l.device, &value) == 0) s.power_w = value / 1000.0;
    if (Library::Memory m{}; l.memory && l.memory(l.device, &m) == 0) { s.memory_used = m.used; s.memory_total = m.total; }
    if (Library::Rates r{}; l.rates && l.rates(l.device, &r) == 0) s.utilization = r.gpu;
    char text[96] = "";
    if (l.name && l.name(l.device, text, sizeof text) == 0) s.name = text;
    if (l.driver && l.driver(text, sizeof text) == 0) s.driver = text;
    return s;
}

}  // namespace frameshift
