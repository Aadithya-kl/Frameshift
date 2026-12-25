#pragma once

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstdio>
#include <stdexcept>
#include <string>

inline void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    char text[160];
    std::snprintf(text, sizeof text, "%s failed (0x%08lx)", what, static_cast<unsigned long>(result));
    throw std::runtime_error(text);
}

// Embed source so the executable runs from any working directory.
inline constexpr char sky_source[] = R"hlsl(
cbuffer Settings : register(b0) {
    float time;
    uint steps;
    float2 view;
    float2 size;
    float2 unused;
};

// Clockwise winding: the default rasterizer state culls the other order.
float4 vertex(uint id : SV_VertexID) : SV_Position {
    return float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1);
}

// A curtain of plasma above a rippled lake. Midpoint quadrature over depth
// keeps brightness roughly constant as the sampling budget changes.
float4 pixel(float4 position : SV_Position) : SV_Target {
    // The scene is 640 units high at any window size.
    float2 p = (position.xy * (640/size.y) - float2(320*size.x/size.y,305)) / float2(540,-540);
    bool lake = p.y < 0;
    p.y = abs(p.y);
    if (lake) {
        p.x += .003 * sin(87*p.x + 61*p.y + time);
        p.y += .009 * sin(185*p.y + 3*sin(8*p.x + time) + time);
    }
    p += view;
    float3 color = lerp(float3(.05,.1,.19), float3(.004,.009,.04), saturate(p.y*2));
    float2 cell = floor(p * 250);
    float star = frac(sin(dot(cell,float2(12.9898,78.233))) * 43758.5453);
    color += smoothstep(.993,1,star) * .5;
    float radius = length(p - float2(-.43,.19));
    color += float3(.9,.56,.32) * (1 - smoothstep(.085,.088,radius) + .3*exp(-10*radius));

    float3 glow = 0;
    [loop] for (uint i=0; i<steps; ++i) {
        float depth = (i+.5) / steps;
        float2 q = float2(p.x * (1+depth) + .075*time, depth);
        float bend = sin(5*q.x + 2*q.y + .42*time);
        float fold = sin(12*q.x + 6*q.y + bend * 2.7);
        float filament = .5 + .5*sin(102*q.x + 33*fold + 6*bend);
        float altitude = p.y - (.22 + .11*bend + .05*fold - .1*depth);
        float density = smoothstep(-.015,.013,altitude) * exp(-11*abs(altitude));
        float3 tint = lerp(float3(.04,1,.67),float3(.51,.12,1),saturate(altitude*6));
        glow += tint * density * (.07 + filament * filament);
    }
    color += glow * (4.5/steps);
    if (lake) color *= float3(.34,.5,.65);
    return float4(pow(saturate(color),.65),1);
}
)hlsl";

// Draws the scene. `steps` sets the GPU cost, which grows linearly with it.
class Sky {
public:
    explicit Sky(ID3D11Device* device) {
        const auto vertex = compile("vertex", "vs_5_0"), pixel = compile("pixel", "ps_5_0");
        check(device->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &vertex_), "vertex shader");
        check(device->CreatePixelShader(pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, &pixel_), "pixel shader");
        const D3D11_BUFFER_DESC desc{sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        check(device->CreateBuffer(&desc, nullptr, &constants_), "constant buffer");
    }
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target, unsigned width, unsigned height, float time,
              unsigned steps, float pan) {
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        const Constants values{time, steps, {pan, 0}, {w, h}, {}};
        context->UpdateSubresource(constants_.Get(), 0, nullptr, &values, 0, 0);
        const D3D11_VIEWPORT viewport{0, 0, w, h, 0, 1};
        context->RSSetViewports(1, &viewport);
        context->RSSetState(nullptr);
        context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        context->OMSetRenderTargets(1, &target, nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(vertex_.Get(), nullptr, 0);
        context->PSSetShader(pixel_.Get(), nullptr, 0);
        context->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
        context->Draw(3, 0);
    }

private:
    struct Constants {
        float time;
        unsigned steps;
        float view[2], size[2], unused[2];
    };
    static Microsoft::WRL::ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
        Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
        const HRESULT result = D3DCompile(sky_source, sizeof sky_source - 1, "sky", nullptr, nullptr, entry, target,
                                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
        if (FAILED(result) && errors) throw std::runtime_error(static_cast<const char*>(errors->GetBufferPointer()));
        check(result, "D3DCompile");
        return code;
    }
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
};
