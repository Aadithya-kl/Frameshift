// Independent foreground workload. It knows nothing about FrameShift and shares
// no memory with it. Frame data is written to a CSV only after rendering ends.
#include <windows.h>
#include <timeapi.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "sky.hpp"

using Microsoft::WRL::ComPtr;

namespace {

struct Options {
    double seconds = 10;
    double target_fps = 60;  // 0 removes the frame limiter
    unsigned steps = 100;
    unsigned in_flight = 1;  // frames the CPU may have queued, counting the one it is starting
    std::string scenario = "steady";
    std::string csv;
    std::string capture;  // binary PPM of the last frame
    std::wstring adapter = L"NVIDIA";
};

struct Frame {
    long long start, done;
    unsigned steps;
};

long long now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

double parse_number(const std::string& name, const std::string& text, double low, double high) {
    size_t used = 0;
    double value = 0;
    try { value = std::stod(text, &used); } catch (const std::exception&) { used = 0; }
    if (used != text.size() || text.empty() || !(value >= low && value <= high))
        throw std::runtime_error("invalid value for " + name + ": " + text);
    return value;
}

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string name = argv[i];
        if (i + 1 == argc) throw std::runtime_error("unknown option or missing value: " + name);
        const std::string value = argv[++i];
        if (name == "--seconds") o.seconds = parse_number(name, value, .1, 3600);
        else if (name == "--target-fps") o.target_fps = parse_number(name, value, 0, 1000);
        else if (name == "--steps") o.steps = static_cast<unsigned>(parse_number(name, value, 1, 5000));
        else if (name == "--in-flight") o.in_flight = static_cast<unsigned>(parse_number(name, value, 1, 3));
        else if (name == "--scenario") o.scenario = value;
        else if (name == "--csv") o.csv = value;
        else if (name == "--capture") o.capture = value;
        else if (name == "--adapter") o.adapter.assign(value.begin(), value.end());
        else throw std::runtime_error("unknown option: " + name);
    }
    if (o.scenario != "steady" && o.scenario != "dynamic")
        throw std::runtime_error("scenario must be steady or dynamic");
    return o;
}

// Load depends on elapsed time, not frame count, so every policy meets the
// same demand at the same moment however many frames it lets through.
unsigned load(const Options& o, double t) {
    if (o.scenario == "steady") return o.steps;
    const double phase = std::fmod(t, 10.0);
    double scale = .35;                                   // light
    if (phase >= 2 && phase < 4) scale = .7;              // medium
    else if (phase >= 4 && phase < 6) scale = 1;          // heavy
    else if (phase >= 6 && phase < 8)                     // 200 ms spikes over light
        scale = std::fmod(phase, .5) < .2 ? 1.0 : .35;
    return std::max(1u, static_cast<unsigned>(o.steps * scale));
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, w, l);
}

// Records when each frame's fence completes. Frame ids start at 1.
class FrameWaiter {
public:
    explicit FrameWaiter(ID3D11Fence* fence) : fence_(fence), event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        if (!event_) throw std::runtime_error("cannot create an event");
        thread_ = std::thread([this] { loop(); });
    }
    ~FrameWaiter() {
        if (thread_.joinable()) finish();
        CloseHandle(event_);
    }
    FrameWaiter(const FrameWaiter&) = delete;
    FrameWaiter& operator=(const FrameWaiter&) = delete;

    void expect(UINT64 id) {
        { std::lock_guard lock(mutex_); expected_ = id; }
        changed_.notify_all();
    }
    void wait_for(UINT64 id) {
        std::unique_lock lock(mutex_);
        const bool ok = changed_.wait_for(lock, std::chrono::seconds(6), [&] { return failed_ || done_.size() >= id; });
        if (!ok || failed_) throw std::runtime_error("GPU did not finish a frame");
    }
    std::vector<long long> finish() {
        { std::lock_guard lock(mutex_); closing_ = true; }
        changed_.notify_all();
        thread_.join();
        return done_;
    }

private:
    void loop() {
        for (UINT64 id = 1;; ++id) {
            {
                std::unique_lock lock(mutex_);
                changed_.wait(lock, [&] { return closing_ || expected_ >= id; });
                if (expected_ < id) return;
            }
            const bool ok = SUCCEEDED(fence_->SetEventOnCompletion(id, event_)) && WaitForSingleObject(event_, 5000) == WAIT_OBJECT_0;
            const long long time = now();
            {
                std::lock_guard lock(mutex_);
                if (ok) done_.push_back(time);
                else failed_ = true;
            }
            changed_.notify_all();
            if (!ok) return;
        }
    }
    ID3D11Fence* fence_;
    HANDLE event_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<long long> done_;
    UINT64 expected_ = 0;
    bool closing_ = false, failed_ = false;
    std::thread thread_;
};

void write_image(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* source, const std::string& path) {
    D3D11_TEXTURE2D_DESC desc;
    source->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> copy;
    check(device->CreateTexture2D(&desc, nullptr, &copy), "staging texture");
    context->CopyResource(copy.Get(), source);
    D3D11_MAPPED_SUBRESOURCE data;
    check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data), "Map");
    FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) throw std::runtime_error("cannot write " + path);
    std::fprintf(file, "P6 %u %u 255\n", desc.Width, desc.Height);
    for (unsigned y = 0; y < desc.Height; ++y) {
        const auto* row = static_cast<const unsigned char*>(data.pData) + static_cast<size_t>(y) * data.RowPitch;
        for (unsigned x = 0; x < desc.Width; ++x) std::fwrite(row + 4 * x, 1, 3, file);
    }
    context->Unmap(copy.Get(), 0);
    if (std::fclose(file)) throw std::runtime_error("cannot finish " + path);
}

int run(const Options& o) {
    constexpr unsigned width = 960, height = 640;
    ComPtr<IDXGIFactory6> factory;
    check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    ComPtr<IDXGIAdapter1> adapter;
    DXGI_ADAPTER_DESC1 description{};
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> candidate;
        if (factory->EnumAdapters1(i, &candidate) == DXGI_ERROR_NOT_FOUND) break;
        check(candidate->GetDesc1(&description), "GetDesc1");
        if (std::wstring(description.Description).find(o.adapter) != std::wstring::npos) { adapter = candidate; break; }
    }
    if (!adapter) throw std::runtime_error("no matching graphics adapter");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW type{};
    type.lpfnWndProc = window_proc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursor(nullptr, IDC_ARROW);
    type.lpszClassName = L"FrameShiftScene";
    RegisterClassW(&type);
    RECT area{0, 0, width, height};
    AdjustWindowRect(&area, WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME, FALSE);
    HWND window = CreateWindowW(type.lpszClassName, L"Aurora benchmark", WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME, 80, 80,
                                area.right - area.left, area.bottom - area.top, nullptr, nullptr, type.hInstance, nullptr);
    if (!window) throw std::runtime_error("CreateWindow failed");
    ShowWindow(window, SW_SHOWNORMAL);

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device,
                            nullptr, &context), "D3D11CreateDevice");
    ComPtr<ID3D11Device5> device5;
    ComPtr<ID3D11DeviceContext4> context4;
    check(device.As(&device5), "ID3D11Device5");
    check(context.As(&context4), "ID3D11DeviceContext4");

    DXGI_SWAP_CHAIN_DESC1 chain_desc{};
    chain_desc.Width = width;
    chain_desc.Height = height;
    chain_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    chain_desc.SampleDesc.Count = 1;
    chain_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    chain_desc.BufferCount = 3;
    chain_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    chain_desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    ComPtr<IDXGISwapChain1> chain;
    check(factory->CreateSwapChainForHwnd(device.Get(), window, &chain_desc, nullptr, nullptr, &chain), "CreateSwapChain");
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> target;
    check(chain->GetBuffer(0, IID_PPV_ARGS(&back)), "GetBuffer");
    check(device->CreateRenderTargetView(back.Get(), nullptr, &target), "CreateRenderTargetView");

    Sky sky(device.Get());

    ComPtr<ID3D11Fence> fence;
    check(device5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) throw std::runtime_error("cannot create synchronization objects");

    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    const double ticks = static_cast<double>(frequency.QuadPart);
    const long long period = o.target_fps > 0 ? std::llround(ticks / o.target_fps) : 0;
    std::vector<Frame> frames;
    frames.reserve(static_cast<size_t>(o.seconds * (o.target_fps > 0 ? o.target_fps : 2000)) + 16);

    // Completion times come from a separate thread, because with several frames in
    // flight the rendering thread is busy with the next one.
    FrameWaiter waiter(fence.Get());

    timeBeginPeriod(1);
    const long long begin = now();
    long long next = begin;
    bool open = true;
    for (UINT64 id = 1; open; ++id) {
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) {
            if (message.message == WM_QUIT) open = false;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (const long long wait = next - now(); period && wait > 0) {
            LARGE_INTEGER due;
            due.QuadPart = -std::max(1LL, static_cast<long long>(wait * 1e7 / ticks));
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 1000);
        }
        if (id > o.in_flight) waiter.wait_for(id - o.in_flight);
        const long long start = now();
        const double t = (start - begin) / ticks;
        if (t >= o.seconds) break;
        // A limiter keeps its cadence after a small slip and restarts after a large one.
        next = std::max(next + period, start);

        const unsigned steps = load(o, t);
        sky.draw(context.Get(), target.Get(), width, height, static_cast<float>(t), steps, static_cast<float>(.05 * std::sin(t * .3)));
        // Flip-discard leaves buffer contents undefined after Present, so read before it.
        if (!o.capture.empty() && t + .1 >= o.seconds) {
            write_image(device.Get(), context.Get(), back.Get(), o.capture);
            break;
        }
        check(context4->Signal(fence.Get(), id), "Signal");
        check(chain->Present(0, DXGI_PRESENT_ALLOW_TEARING), "Present");
        waiter.expect(id);
        frames.push_back({start, 0, steps});
        if (o.in_flight == 1) waiter.wait_for(id);  // before pacing, so the limiter sees the real end
    }
    const std::vector<long long> done = waiter.finish();
    for (size_t i = 0; i < frames.size(); ++i) frames[i].done = done.at(i);
    timeEndPeriod(1);
    CloseHandle(timer);
    if (IsWindow(window)) DestroyWindow(window);

    if (!o.csv.empty()) {
        FILE* file = std::fopen(o.csv.c_str(), "w");
        if (!file) throw std::runtime_error("cannot write " + o.csv);
        std::fprintf(file, "# qpc_frequency=%lld target_fps=%g scenario=%s steps=%u\nstart_qpc,done_qpc,steps\n",
                     frequency.QuadPart, o.target_fps, o.scenario.c_str(), o.steps);
        for (const Frame& f : frames) std::fprintf(file, "%lld,%lld,%u\n", f.start, f.done, f.steps);
        if (std::fclose(file)) throw std::runtime_error("cannot finish " + o.csv);
    }
    double busy = 0;
    for (const Frame& f : frames) busy += (f.done - f.start) / ticks;
    std::printf("adapter=%ls frames=%zu mean_response_ms=%.3f\n", description.Description, frames.size(),
                frames.empty() ? 0 : 1e3 * busy / frames.size());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(parse(argc, argv));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "fs_scene: %s\n", error.what());
        return 1;
    }
}
