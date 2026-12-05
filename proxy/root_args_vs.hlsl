// The root arguments an indirect draw's signature sets, per command (0.123.0),
// read without touching the state of the application's argument buffer: the
// shim replays each command of the application's ExecuteIndirect alone with a
// signature of its own reading the same bytes, every root argument as root
// constants (a root view's address as two) into b0 here, in a pipeline of
// this vertex shader alone. Every vertex writes the command's record at u0,
// bound at the command's: 1, then (0.124.0) three dwords of group counts a
// mesh shader writes (root_args_ms.hlsl), then all 62 constants, the first as
// many as the signature sets its own. A command that draws nothing runs no
// vertex and leaves its record 0; it needs none.
//
// The compiled form is proxy/root_args_vs.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T vs_6_0 -E main -Vn g_rootArgsVS
//       -Fh proxy\root_args_vs.h proxy\root_args_vs.hlsl

#define RS "RootConstants(num32BitConstants=62, b0), UAV(u0)"

cbuffer V : register(b0) { uint4 v[16]; };   // 62 used, the root signature's
RWByteAddressBuffer o : register(u0);

[RootSignature(RS)]
float4 main() : SV_Position {
    o.Store(0, 1);
    for (uint j = 0; j < 62; ++j) o.Store((4 + j) * 4, v[j >> 2][j & 3]);
    return float4(2, 2, 2, 1);   // outside the view: nothing rasterized
}
