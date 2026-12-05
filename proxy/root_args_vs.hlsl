// The root arguments an indirect draw's signature sets, per command (0.123.0),
// read without touching the state of the application's argument buffer: the
// shim replays each command of the application's ExecuteIndirect alone with a
// signature of its own reading the same bytes, every root argument as root
// constants (a root view's address as two) into b0 here, in a pipeline of
// this vertex shader alone. Every vertex writes the command's record: 1, then
// the n dwords, at dword `base` of u0. A command that draws nothing runs no
// vertex and leaves its record 0; it needs none.
//
// The compiled form is proxy/root_args_vs.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T vs_6_0 -E main -Vn g_rootArgsVS
//       -Fh proxy\root_args_vs.h proxy\root_args_vs.hlsl

#define RS "RootConstants(num32BitConstants=60, b0), UAV(u0), RootConstants(num32BitConstants=2, b1)"

cbuffer V : register(b0) { uint4 v[15]; };
cbuffer M : register(b1) { uint base; uint n; };
RWByteAddressBuffer o : register(u0);

[RootSignature(RS)]
float4 main() : SV_Position {
    o.Store(base * 4, 1);
    for (uint j = 0; j < n; ++j) o.Store((base + 1 + j) * 4, v[j >> 2][j & 3]);
    return float4(2, 2, 2, 1);   // outside the view: nothing rasterized
}
