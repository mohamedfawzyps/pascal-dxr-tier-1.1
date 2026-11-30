// The group counts of an indirect DispatchMesh of a RayQuery mesh shader
// (0.107.0), read without touching the state of the application's argument
// buffer: proxy/group_count.hlsl's capture, as a mesh shader. The shim
// replays each command of the application's ExecuteIndirect with this shader
// in a copy of the application's mesh pipeline (its pixel shader dropped),
// the UAV at that command's 12 bytes; every group outputs nothing, and the
// groups on each axis record SV_GroupID + 1 with an atomic max.
//
// The compiled form is proxy/group_count_ms.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T ms_6_5 -E main -Vn g_groupCountMS
//       -Fh proxy\group_count_ms.h proxy\group_count_ms.hlsl

#define RS "UAV(u0)"

RWByteAddressBuffer counts : register(u0);

struct V { float4 p : SV_Position; };

[RootSignature(RS)]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void main(uint3 gid : SV_GroupID, out vertices V v[1], out indices uint3 t[1]) {
    SetMeshOutputCounts(0, 0);
    // Never run (a group id is below 65536 on every axis); the validator wants
    // every element of an output written somewhere.
    if (gid.x > 65535) v[0].p = 0;
    uint unused;
    if (gid.y == 0 && gid.z == 0) counts.InterlockedMax(0, gid.x + 1, unused);
    if (gid.x == 0 && gid.z == 0) counts.InterlockedMax(4, gid.y + 1, unused);
    if (gid.x == 0 && gid.y == 0) counts.InterlockedMax(8, gid.z + 1, unused);
}
