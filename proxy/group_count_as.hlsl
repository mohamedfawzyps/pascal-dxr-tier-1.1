// The group counts of an indirect DispatchMesh with an amplification shader
// (0.110.0): there the counts are the amplification shader's groups, so the
// capture (proxy/group_count_ms.hlsl's) is an amplification shader, `amain`,
// dispatching no mesh groups, beside a mesh shader `mmain` declaring the same
// payload (the two stages' payloads agree) and outputting nothing. Each
// command of the application's ExecuteIndirect is replayed alone on a copy of
// its pipeline with both, the UAV at that command's 12 bytes.
//
// The compiled forms are proxy/group_count_as.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T as_6_5 -E amain -Vn g_groupCountAS
//       -Fh proxy\group_count_as.h proxy\group_count_as.hlsl
//   C:\DW\DXC\bin\x64\dxc.exe -T ms_6_5 -E mmain -Vn g_groupCountASMS
//       -Fh proxy\group_count_asms.h proxy\group_count_as.hlsl

#define RS "UAV(u0)"

RWByteAddressBuffer counts : register(u0);

struct P { uint u; };
groupshared P pay;

[RootSignature(RS)]
[numthreads(1, 1, 1)]
void amain(uint3 gid : SV_GroupID) {
    uint unused;
    if (gid.y == 0 && gid.z == 0) counts.InterlockedMax(0, gid.x + 1, unused);
    if (gid.x == 0 && gid.z == 0) counts.InterlockedMax(4, gid.y + 1, unused);
    if (gid.x == 0 && gid.y == 0) counts.InterlockedMax(8, gid.z + 1, unused);
    pay.u = 0;
    DispatchMesh(0, 0, 0, pay);
}

struct V { float4 p : SV_Position; };

[RootSignature(RS)]
[numthreads(1, 1, 1)]
[outputtopology("triangle")]
void mmain(uint3 gid : SV_GroupID, in payload P p, out vertices V v[1], out indices uint3 t[1]) {
    SetMeshOutputCounts(0, 0);
    // Never run (no mesh group is dispatched); the validator wants every
    // element of an output written somewhere.
    if (p.u > 1) v[0].p = 0;
}
