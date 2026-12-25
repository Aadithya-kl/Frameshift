#pragma once

#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <windows.h>
#include <wrl/client.h>

#include <string>

// A Direct3D 11 window with an ImGui context, on a chosen adapter.
class Window {
public:
    Window(const wchar_t* title, int width, int height, const std::string& adapter);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool begin();            // pumps messages and starts an ImGui frame; false once closed
    void end(int interval);  // draws ImGui and presents
    void save(const std::string& path);  // call between begin() and end(): the next end() writes a PPM image

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return context_.Get(); }
    ID3D11RenderTargetView* target() const { return target_.Get(); }
    unsigned width() const { return width_; }
    unsigned height() const { return height_; }
    bool minimized() const { return IsIconic(window_) != 0; }

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    void make_target();
    void write_image();
    HWND window_ = nullptr;
    unsigned width_ = 0, height_ = 0;
    bool resized_ = false;
    std::string image_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> chain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
};
