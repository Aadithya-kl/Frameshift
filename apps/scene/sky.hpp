#pragma once

// Embed source so the executable runs from any working directory.
constexpr char sky_source[] = R"hlsl(
cbuffer Settings : register(b0) {
    float time;
    uint steps;
    float2 view;
};

// Clockwise winding: the default rasterizer state culls the other order.
float4 vertex(uint id : SV_VertexID) : SV_Position {
    return float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1);
}

// A curtain of plasma above a rippled lake. Midpoint quadrature over depth
// keeps brightness roughly constant as the sampling budget changes.
float4 pixel(float4 position : SV_Position) : SV_Target {
    float2 p = (position.xy - float2(480,305)) / float2(540,-540);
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
