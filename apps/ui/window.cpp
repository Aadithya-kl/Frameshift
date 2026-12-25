#include "window.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
void check(HRESULT result, const char* what) {
    if (FAILED(result)) throw std::runtime_error(std::string(what) + " failed");
}
}  // namespace

LRESULT CALLBACK Window::procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(window, message, w, l)) return 1;
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_SIZE && self && w != SIZE_MINIMIZED) {
        self->width_ = LOWORD(l);
        self->height_ = HIWORD(l);
        self->resized_ = true;
    }
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, w, l);
}

Window::Window(const wchar_t* title, int width, int height, const std::string& adapter_name) {
    Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter, chosen;
    for (UINT i = 0; !chosen && factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        check(adapter->GetDesc1(&d), "GetDesc1");
        const std::wstring name = d.Description;
        if (name.find(std::wstring(adapter_name.begin(), adapter_name.end())) != std::wstring::npos) chosen = adapter;
    }
    // Any adapter will do if the preferred one is missing.
    check(D3D11CreateDevice(chosen.Get(), chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                            D3D11_SDK_VERSION, &device_, nullptr, &context_), "D3D11CreateDevice");

    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSW type{};
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursor(nullptr, IDC_ARROW);
    type.lpszClassName = L"FrameShiftWindow";
    RegisterClassW(&type);
    RECT area{0, 0, width, height};
    AdjustWindowRect(&area, WS_OVERLAPPEDWINDOW, FALSE);
    window_ = CreateWindowW(type.lpszClassName, title, WS_OVERLAPPEDWINDOW, 60, 40, area.right - area.left, area.bottom - area.top,
                            nullptr, nullptr, type.hInstance, nullptr);
    if (!window_) throw std::runtime_error("CreateWindow failed");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    RECT client;
    GetClientRect(window_, &client);
    width_ = static_cast<unsigned>(client.right);
    height_ = static_cast<unsigned>(client.bottom);

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 3;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    check(factory->CreateSwapChainForHwnd(device_.Get(), window_, &desc, nullptr, nullptr, &chain_), "CreateSwapChain");
    make_target();

    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const float scale = ImGui_ImplWin32_GetDpiScaleForHwnd(window_);
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().FontScaleDpi = scale;
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\segoeui.ttf") != INVALID_FILE_ATTRIBUTES)
        ImGui::GetIO().Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 17);
    ImGui_ImplWin32_Init(window_);
    ImGui_ImplDX11_Init(device_.Get(), context_.Get());
    ShowWindow(window_, SW_SHOWNORMAL);
}

Window::~Window() {
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    if (IsWindow(window_)) DestroyWindow(window_);
}

void Window::make_target() {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back;
    check(chain_->GetBuffer(0, IID_PPV_ARGS(&back)), "GetBuffer");
    check(device_->CreateRenderTargetView(back.Get(), nullptr, &target_), "CreateRenderTargetView");
}

bool Window::begin() {
    for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) {
        if (message.message == WM_QUIT) return false;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (resized_) {
        resized_ = false;
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        target_.Reset();
        check(chain_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0), "ResizeBuffers");
        make_target();
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    return true;
}

void Window::end(int interval) {
    ImGui::Render();
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (!image_.empty()) write_image();
    const HRESULT result = chain_->Present(static_cast<UINT>(interval), 0);
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) throw std::runtime_error("the graphics device was lost");
    if (minimized() || result == DXGI_STATUS_OCCLUDED) Sleep(100);  // Present does not wait for an invisible window
}

void Window::save(const std::string& path) { image_ = path; }

void Window::write_image() {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back, copy;
    check(chain_->GetBuffer(0, IID_PPV_ARGS(&back)), "GetBuffer");
    D3D11_TEXTURE2D_DESC desc;
    back->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(device_->CreateTexture2D(&desc, nullptr, &copy), "staging texture");
    context_->CopyResource(copy.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE data;
    check(context_->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &data), "Map");
    if (FILE* file = std::fopen(image_.c_str(), "wb")) {
        std::fprintf(file, "P6 %u %u 255\n", desc.Width, desc.Height);
        for (unsigned y = 0; y < desc.Height; ++y)
            for (unsigned x = 0; x < desc.Width; ++x)
                std::fwrite(static_cast<const char*>(data.pData) + static_cast<size_t>(y) * data.RowPitch + 4 * x, 1, 3, file);
        std::fclose(file);
    }
    context_->Unmap(copy.Get(), 0);
    image_.clear();
}
