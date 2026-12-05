// proxy/root_args_vs.hlsl as a mesh shader (0.123.0), for an indirect
// DispatchMesh's signature: every group writes the command's record and
// outputs nothing. A command of no groups leaves its record 0. Its group
// counts too (0.124.0), at dwords 1 to 3, as proxy/group_count_ms.hlsl
// counts them: the grid for a RayQuery mesh or amplification shader's split,
// read at submit (the application's signature runs on no root signature but
// its own, so not by that capture when it sets root arguments).
//
// The compiled form is proxy/root_args_ms.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T ms_6_5 -E main -Vn g_rootArgsMS
//       -Fh proxy\root_args_ms.h proxy\root_args_ms.hlsl

#define RS "RootConstants(num32BitConstants=62, b0), UAV(u0)"

cbuffer V : register(b0) { uint4 v[16]; };   // 62 used, the root signature's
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
    o.Store(0, 1);
    uint unused;
    if (gid.y == 0 && gid.z == 0) o.InterlockedMax(4, gid.x + 1, unused);
    if (gid.x == 0 && gid.z == 0) o.InterlockedMax(8, gid.y + 1, unused);
    if (gid.x == 0 && gid.y == 0) o.InterlockedMax(12, gid.z + 1, unused);
    for (uint j = 0; j < 62; ++j) o.Store((4 + j) * 4, v[j >> 2][j & 3]);
}
