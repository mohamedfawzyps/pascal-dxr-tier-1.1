// proxy/root_args_vs.hlsl as a mesh shader (0.123.0), for an indirect
// DispatchMesh's signature: every group writes the command's record and
// outputs nothing. A command of no groups leaves its record 0.
//
// The compiled form is proxy/root_args_ms.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T ms_6_5 -E main -Vn g_rootArgsMS
//       -Fh proxy\root_args_ms.h proxy\root_args_ms.hlsl

#define RS "RootConstants(num32BitConstants=60, b0), UAV(u0), RootConstants(num32BitConstants=2, b1)"

cbuffer V : register(b0) { uint4 v[15]; };
cbuffer M : register(b1) { uint base; uint n; };
RWByteAddressBuffer o : register(u0);

struct P { float4 p : SV_Position; };

[RootSignature(RS)]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void main(uint3 gid : SV_GroupID, out vertices P vo[1], out indices uint3 t[1]) {
    SetMeshOutputCounts(0, 0);
    // Never run (a group id is below 65536 on every axis); the validator wants
    // every element of an output written somewhere.
    if (gid.x > 65535) vo[0].p = 0;
    o.Store(base * 4, 1);
    for (uint j = 0; j < n; ++j) o.Store((base + 1 + j) * 4, v[j >> 2][j & 3]);
}
